#include "client.h"

#include "app_log.h"
#include "dm/input_math.h"

#include <algorithm>
#include <android/log.h>
#include <arpa/inet.h>
#include <android/native_window.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LOG_TAG "DMClient"
#define LOGI(...) app_log(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace dm {
namespace {

uint64_t mono_us() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

const char* codec_label(proto::Codec c) {
    return c == proto::Codec::H264 ? "H.264" : c == proto::Codec::AV1 ? "AV1" : "HEVC";
}

std::string size_text(uint32_t w, uint32_t h) { return std::to_string(w) + "x" + std::to_string(h); }

int connect_tcp(const std::string& host, uint16_t port, std::string& error) {
    int why = ETIMEDOUT;
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
        LOGI("can't find the PC by its name");
        error = "Can't resolve " + host;
        return -1;
    }
    int fd = -1;
    for (addrinfo* a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        timeval tv{5, 0};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        why = errno == EINPROGRESS ? ETIMEDOUT : errno;  // how Linux reports a connect() that ran out of time
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        // Refused: the PC is there but nothing listens. Timed out: wrong network, PC asleep or a firewall.
        LOGI("can't reach the PC on port %u: %s", port, strerror(why));
        error = "Can't reach " + host + ":" + std::to_string(port) + " - is DisplayMaster running on the PC?";
        return -1;
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    int rcvbuf = 4 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    timeval none{0, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &none, sizeof none);
    // Receive timeout so pings/stats keep ticking while the desktop is static.
    timeval tick{0, 250000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tick, sizeof tick);
    return fd;
}

}  // namespace

Client::~Client() {
    disconnect();
    set_surface(nullptr);
}

void Client::connect(const std::string& host, uint16_t port, const proto::Hello& hello,
                     std::optional<noise::Key> identity) {
    disconnect();
    video_config_us_ = 0;
    udp_lost_ = 0;
    udp_recovered_ = 0;
    rtt_ms_ = 0;
    last_key_request_us_ = 0;
    running_ = true;
    {
        std::lock_guard lock(state_mu_);
        need_confirmation_ = false;
        pair_decision_ = -1;
    }
    thread_ = std::thread([this, host, port, hello, identity] { run(host, port, hello, identity); });
}

void Client::disconnect() {
    {
        std::lock_guard lock(state_mu_);
        running_ = false;
        const int fd = sock_.exchange(-1);  // mark user cancellation before waking run()
        if (fd >= 0) {
            say_bye_locked(fd, "disconnected on the device");
            shutdown(fd, SHUT_RDWR);
        }
    }
    pair_cv_.notify_all();
    if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    std::lock_guard lock(dec_mu_);
    decoder_.release();
    have_config_ = false;
    decoder_failed_ = false;
    decoder_restart_us_ = 0;
}

void Client::confirm_pairing(bool codes_match) {
    std::lock_guard lock(state_mu_);
    pair_decision_ = codes_match ? 1 : 0;
    pair_cv_.notify_all();
}

bool Client::wait_for_pairing_confirmation() {
    std::unique_lock lock(state_mu_);
    if (!need_confirmation_) return true;
    pair_cv_.wait(lock, [this] { return pair_decision_ >= 0 || !running_; });
    return pair_decision_ == 1 && running_;
}

void Client::set_surface(ANativeWindow* window) {
    std::lock_guard lock(dec_mu_);
    if (window_) ANativeWindow_release(window_);
    window_ = window;
    if (!window_) {
        decoder_.release();
        return;
    }
    reconfigure_decoder_locked();
}

void Client::say_bye_locked(int fd, const std::string& reason) {
    // Best-effort, for the PC's log. Never wait behind an input send to a stalled PC.
    std::unique_lock writer(send_mu_, std::try_to_lock);
    if (!writer) return;
    auto bye = proto::encode(proto::Bye{reason});
    if (channel_) bye = channel_->seal(bye);
    ::send(fd, bye.data(), bye.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
}

void Client::decoder_failed_locked() {
    // Called on the UI, TCP or UDP thread. Never join a worker or notify the UI
    // under dec_mu_. The receive loop owns teardown and the final state change.
    decoder_failed_ = true;
    running_ = false;
    std::lock_guard lock(state_mu_);
    const int fd = sock_;
    if (fd < 0) return;
    // A PC from before 0.7.2 doesn't know the decoder's limits and may send too big a picture.
    std::string limit;
    for (const auto& l : decode_limits_) {
        const Size want{config_.width, config_.height};
        if (l.codec == config_.codec &&
            fit_into_boxes(want, {l.landscape_w, l.landscape_h}, {l.portrait_w, l.portrait_h}) != want)
            limit = ", its decoder plays at most " + size_text(l.landscape_w, l.landscape_h) + ", upright " +
                    size_text(l.portrait_w, l.portrait_h);
    }
    say_bye_locked(fd, std::string("the device can't play the video (") + codec_label(config_.codec) + " " +
                           size_text(config_.width, config_.height) + ", " + decoder_.error() + limit + ")");
    shutdown(fd, SHUT_RDWR);
}

void Client::reconfigure_decoder_locked() {
    if (!running_ || !window_ || !have_config_) return;
    if (!decoder_.configure(window_, config_, sdk_int_)) {
        decoder_failed_locked();
        return;
    }
    send(proto::RequestKeyframe{});
}

void Client::send_raw(const std::vector<uint8_t>& data) {
    std::lock_guard lock(send_mu_);
    const int fd = sock_;
    if (fd < 0) return;
    const std::vector<uint8_t> sealed = channel_ ? channel_->seal(data) : std::vector<uint8_t>();
    const std::vector<uint8_t>& out = channel_ ? sealed : data;
    size_t off = 0;
    while (off < out.size()) {
        const ssize_t n = ::send(fd, out.data() + off, out.size() - off, MSG_NOSIGNAL);
        if (n <= 0) return;
        off += static_cast<size_t>(n);
    }
}

// Noise XX as the initiator (see dm/noise.h). Afterwards channel_ seals and opens frames.
bool Client::handshake(int fd, const noise::Key& identity, proto::FrameParser& parser, std::string& error) {
    noise::HandshakeXX hs(noise::HandshakeXX::Role::Initiator, noise::KeyPair::from_private(identity),
                          noise::prologue());
    std::vector<uint8_t> out, payload;
    hs.write_message({}, out);
    send_raw(noise::handshake_frame(out));

    proto::RawMessage msg;
    std::vector<uint8_t> buf(64 * 1024);
    const uint64_t deadline = mono_us() + 10000000;
    while (!parser.next(msg)) {
        if (!running_) return false;
        if (mono_us() > deadline) {
            error = "The PC didn't answer - update DisplayMaster on the PC";
            return false;
        }
        const ssize_t n = recv(fd, buf.data(), buf.size(), 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
        if (n <= 0) {
            // A PC from before encryption drops the unknown first message.
            error = "The PC closed the connection - update DisplayMaster on the PC";
            return false;
        }
        parser.feed(buf.data(), static_cast<size_t>(n));
    }
    if (msg.header.type != proto::MsgType::Handshake || !hs.read_message(msg.payload, payload)) {
        error = "Secure connection to the PC failed";
        return false;
    }
    out.clear();
    hs.write_message({}, out);
    send_raw(noise::handshake_frame(out));

    pairing_code_ = noise::pairing_code(hs.handshake_hash());
    const std::string pc_key = noise::to_hex(hs.remote_static());
    {
        std::lock_guard lock(send_mu_);
        channel_ = std::make_unique<noise::SecureChannel>(hs);
    }
    if (!listener_->is_known_pc(pc_key)) {
        // First time with this PC: both screens show the code, the user confirms it here too.
        {
            std::lock_guard lock(state_mu_);
            need_confirmation_ = true;
        }
        listener_->on_pairing(pairing_code_, pc_key);
    }
    LOGI("encrypted connection established");
    return true;
}

void Client::run(std::string host, uint16_t port, proto::Hello hello, std::optional<noise::Key> identity) {
    sdk_int_ = hello.sdk_int;
    pairing_code_.clear();  // USB has none; don't show a previous Wi-Fi connection's code
    LOGI("connecting over %s, app %s", hello.transport == proto::Transport::UsbAdb ? "USB" : "Wi-Fi", hello.app_version.c_str());
    {
        std::string limits;
        for (const auto& l : hello.decode_limits)
            limits += std::string(limits.empty() ? "" : ", ") + codec_label(l.codec) + " " +
                      size_text(l.landscape_w, l.landscape_h) + " (upright " + size_text(l.portrait_w, l.portrait_h) + ")";
        if (!limits.empty()) LOGI("decoders play up to %s", limits.c_str());
        std::lock_guard lock(dec_mu_);
        decode_limits_ = hello.decode_limits;
    }
    listener_->on_state(ClientListener::kConnecting, host);
    std::string error;
    const int fd = connect_tcp(host, port, error);
    if (fd < 0) {
        if (running_.exchange(false)) listener_->on_state(ClientListener::kError, error);
        else listener_->on_state(ClientListener::kDisconnected, "");
        return;
    }
    {
        std::lock_guard lock(state_mu_);
        if (running_) sock_ = fd;  // disconnect may have won while connect_tcp was in progress
    }

    proto::FrameParser parser;
    proto::RawMessage outer, msg;
    std::vector<uint8_t> buf(256 * 1024);
    bool welcomed = false;
    std::string end_reason = "The PC closed the connection";
    bool tell_pc = false;  // we end it: the PC's log should say why

    if (running_ && identity && !handshake(fd, *identity, parser, end_reason)) running_ = false;
    {
        std::lock_guard lock(state_mu_);
        if (need_confirmation_) hello.flags |= proto::kHelloConfirmPairing;  // the PC shows its code too
        hello.flags |= proto::kHelloRecoveryFrames;  // UDP losses are repaired without keyframes
        hello.flags |= proto::kHelloOffersUpdates;   // AppUpdater.kt
        // Declined before Hello (auto-connect to an unknown PC): leave without the PC asking anyone.
        if (need_confirmation_ && pair_decision_ == 0) {
            end_reason = "Pairing cancelled";
            running_ = false;
        }
    }
    if (running_) {
        if (identity) open_udp_socket(hello);  // Wi-Fi: offer a UDP port for video
        send(hello);
    }
    stats_start_us_ = last_ping_us_ = mono_us();
    bytes_ = 0;

    while (running_) {
        const ssize_t n = recv(fd, buf.data(), buf.size(), 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            if (running_) tick_stats();
            continue;
        }
        if (n <= 0) break;
        bytes_ += static_cast<uint64_t>(n);
        parser.feed(buf.data(), static_cast<size_t>(n));
        while (running_ && parser.next(outer)) {
            if (channel_) {
                if (outer.header.type != proto::MsgType::Encrypted || !channel_->open(outer.payload, msg)) {
                    end_reason = "Data from the PC failed verification";
                    tell_pc = true;
                    running_ = false;
                    break;
                }
            } else {
                msg = std::move(outer);
            }
            if (!welcomed && msg.header.type == proto::MsgType::AwaitingApproval) {
                listener_->on_state(ClientListener::kConnecting, std::string(kApprovalPending) + pairing_code_);
                continue;
            }
            if (!welcomed) {
                auto w = msg.header.type == proto::MsgType::Welcome ? proto::decode<proto::Welcome>(msg.payload)
                                                                    : std::nullopt;
                if (!w || !w->accepted) {
                    // Too old (or new) to talk to this PC: its version of the app still helps.
                    if (w && w->version != proto::kVersion && !w->app_version.empty())
                        listener_->on_app_offer(w->app_version);
                    end_reason = w ? w->reason : "Unexpected reply from the PC";
                    running_ = false;
                    break;
                }
                // New PC: no streaming (or input) until the user confirmed the code here too.
                if (!wait_for_pairing_confirmation()) {
                    if (running_) end_reason = "Pairing cancelled";
                    tell_pc = true;
                    running_ = false;
                    break;
                }
                welcomed = true;
                LOGI("connected, waiting for video");
                listener_->on_host_features(w->features);
                if (!w->app_version.empty()) listener_->on_app_offer(w->app_version);
                listener_->on_state(ClientListener::kConnected, w->host_name);
                continue;
            }
            if (msg.header.type == proto::MsgType::Bye) {
                if (auto b = proto::decode<proto::Bye>(msg.payload)) end_reason = b->reason;
                running_ = false;
                break;
            }
            handle(msg);
        }
        if (parser.error()) {
            end_reason = "Corrupt data from the PC";
            tell_pc = true;
            break;
        }
        if (running_) tick_stats();
    }

    bool user_initiated;
    {
        std::lock_guard lock(state_mu_);
        running_ = false;
        user_initiated = sock_.exchange(-1) < 0;
        if (!user_initiated) {
            if (tell_pc) say_bye_locked(fd, end_reason);
            shutdown(fd, SHUT_RDWR);
        }
    }
    stop_udp();
    if (udp_fd_ >= 0) {
        close(udp_fd_);
        udp_fd_ = -1;
    }
    {
        std::lock_guard lock(send_mu_);
        // run() is the only closer. No send can still be using this descriptor.
        close(fd);
        channel_.reset();
    }
    {
        std::lock_guard lock(dec_mu_);
        decoder_.release();
        have_config_ = false;
        if (decoder_failed_) end_reason = "This device can't decode the video format";
    }
    LOGI("session ended: %s", user_initiated ? "disconnected on the device" : end_reason.c_str());
    listener_->on_state(user_initiated ? ClientListener::kDisconnected : ClientListener::kError,
                        user_initiated ? std::string() : end_reason);
}

void Client::handle(const proto::RawMessage& m) {
    switch (m.header.type) {
        case proto::MsgType::VideoFrame:
            if (auto f = proto::decode<proto::VideoFrame>(m.payload)) on_frame(*f);
            break;
        case proto::MsgType::VideoConfig:
            if (auto c = proto::decode<proto::VideoConfig>(m.payload)) {
                video_config_us_ = mono_us();
                if (c->full_width)
                    LOGI("smaller picture for this device's decoder: %s instead of %s",
                         size_text(c->width, c->height).c_str(), size_text(c->full_width, c->full_height).c_str());
                {
                    std::lock_guard lock(dec_mu_);
                    config_ = *c;
                    have_config_ = true;
                    reconfigure_decoder_locked();
                }
                // The first config must still trigger creation of the Android Surface.
                if (!running_) break;
                listener_->on_video_config(*c);
                listener_->on_state(ClientListener::kStreaming, "");
            }
            break;
        case proto::MsgType::VideoTransport:
            if (auto t = proto::decode<proto::VideoTransport>(m.payload)) {
                if (t->udp) start_udp(*t);
                else stop_udp();
            }
            break;
        case proto::MsgType::Pong:
            if (auto p = proto::decode<proto::Pong>(m.payload))
                rtt_ms_ = static_cast<float>(mono_us() - p->echo_time_us) / 1000.0f;
            break;
        case proto::MsgType::Ping:
            if (auto p = proto::decode<proto::Ping>(m.payload)) send(proto::Pong{p->sender_time_us, mono_us()});
            break;
        case proto::MsgType::WindowList:
            if (auto l = proto::decode<proto::WindowList>(m.payload)) listener_->on_window_list(*l);
            break;
        case proto::MsgType::MoveWindowResult:
            if (auto r = proto::decode<proto::MoveWindowResult>(m.payload)) listener_->on_move_result(*r);
            break;
        default: break;
    }
}

void Client::on_frame(const proto::VideoFrame& f) {
    Decoder::Feed r;
    {
        std::lock_guard lock(dec_mu_);
        if (!running_ || !decoder_.ready()) return;  // no surface yet; a keyframe is requested once it exists
        r = decoder_.feed(f);
        if (r == Decoder::Feed::Error) {
            // A codec can break mid-stream (e.g. Android takes it back for another app): start a
            // new one, which asks for a keyframe. Give up if that one breaks right away too.
            const uint64_t now = mono_us();
            if (decoder_restart_us_ && now - decoder_restart_us_ < kDecoderRestartUs) {
                decoder_failed_locked();
            } else {
                LOGI("starting a new decoder");
                ++decoder_restarts_;
                decoder_restart_us_ = now;
                reconfigure_decoder_locked();
            }
        }
    }
    if (r == Decoder::Feed::NeedKeyframe) request_keyframe();
}

void Client::request_keyframe() {
    // Rate-limited: the host answers within a frame or two.
    const uint64_t now = mono_us();
    uint64_t last = last_key_request_us_;
    if (now - last > 200000 && last_key_request_us_.compare_exchange_strong(last, now)) send(proto::RequestKeyframe{});
}

void Client::open_udp_socket(proto::Hello& hello) {
    udp_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_fd_ < 0) return;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    int rcvbuf = 8 * 1024 * 1024;  // a keyframe arrives as a few hundred datagrams
    setsockopt(udp_fd_, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    timeval tick{0, 100000};
    setsockopt(udp_fd_, SOL_SOCKET, SO_RCVTIMEO, &tick, sizeof tick);
    socklen_t len = sizeof a;
    if (bind(udp_fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 ||
        getsockname(udp_fd_, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
        close(udp_fd_);
        udp_fd_ = -1;
        return;
    }
    hello.udp_port = ntohs(a.sin_port);
}

void Client::start_udp(const proto::VideoTransport& t) {
    if (udp_fd_ < 0) return;
    stop_udp();
    udp_on_ = true;
    udp_thread_ = std::thread([this, key = t.key] { udp_loop(key); });
    LOGI("video over UDP");
}

void Client::stop_udp() {
    udp_on_ = false;
    if (udp_thread_.joinable() && udp_thread_.get_id() != std::this_thread::get_id()) udp_thread_.join();
}

void Client::udp_loop(udp::Key key) {
    const udp::Cipher cipher(key);
    udp::FrameAssembler assembler;
    std::vector<uint8_t> datagram(2048), plain;
    const uint64_t started_us = mono_us();
    bool got_frame = false;
    while (running_ && udp_on_) {
        const ssize_t n = recv(udp_fd_, datagram.data(), datagram.size(), 0);
        const uint64_t now = mono_us();
        uint64_t seq = 0;
        if (n > 0 && cipher.open(std::span<const uint8_t>(datagram.data(), static_cast<size_t>(n)), plain, seq)) {
            bytes_ += static_cast<uint64_t>(n);
            assembler.add(plain, now);
        }
        proto::VideoFrame f;
        while (running_ && udp_on_ && assembler.pop(f, now)) {
            got_frame = true;
            // pop() may skip a gap and return the very first frame after it.
            // Do not feed dependent frames first, or invalidate a fresh keyframe.
            uint32_t first, last;
            if (const uint32_t lost = assembler.take_lost(first, last)) {
                udp_lost_ += lost;
                if (!(f.flags & proto::kFrameKey)) {
                    {
                        std::lock_guard lock(dec_mu_);
                        decoder_.resync_after(last);
                    }
                    send(proto::InvalidateFrames{first, last});
                }
            }
            on_frame(f);
        }
        udp_recovered_ += assembler.take_recovered();
        // Even a still desktop needs one complete frame. A single
        // shard must not disable startup fallback for the whole session.
        const uint64_t video_us = video_config_us_;
        const uint64_t since = std::max(started_us, video_us);
        if (!got_frame && video_us && now >= since && now - since > 3000000) {
            // Ask for video on the control connection.
            LOGI("no UDP video arriving - falling back to TCP");
            send(proto::UdpFallback{});
            udp_on_ = false;
        }
    }
}

void Client::tick_stats() {
    const uint64_t now = mono_us();
    if (now - last_ping_us_ >= 1000000) {
        last_ping_us_ = now;
        send(proto::Ping{now});
    }
    const uint64_t elapsed = now - stats_start_us_;
    if (elapsed < 1000000) return;
    Decoder::Stats ds;
    {
        std::lock_guard lock(dec_mu_);
        ds = decoder_.take_stats();
    }
    ClientListener::Stats s;
    s.fps = static_cast<float>(ds.decoded) * 1e6f / static_cast<float>(elapsed);
    s.mbps = static_cast<float>(bytes_) * 8.0f / static_cast<float>(elapsed);
    s.rtt_ms = rtt_ms_;
    s.decode_ms = static_cast<float>(ds.avg_decode_us) / 1000.0f;
    s.dropped = ds.dropped;
    s.udp = udp_on_;
    const uint32_t lost = udp_lost_.exchange(0);
    s.lost_frames = lost;
    listener_->on_stats(s);
    send(proto::ClientStats{ds.decoded, ds.dropped, ds.avg_decode_us, static_cast<uint32_t>(elapsed / 1000), lost,
                            udp_recovered_.exchange(0), decoder_restarts_.exchange(0)});
    stats_start_us_ = now;
    bytes_ = 0;
}

}  // namespace dm
