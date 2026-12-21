// Connection to a DisplayMaster host: handshake, video receive + decode, input send.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "decoder.h"
#include "dm/noise.h"
#include "dm/protocol.h"
#include "dm/udp_video.h"

struct ANativeWindow;

namespace dm {

// on_state(kConnecting, "approval:<code>"): the PC is asking its user to allow this device
// (<code>: the pairing code, empty over USB).
inline constexpr const char* kApprovalPending = "approval:";

class ClientListener {
public:
    virtual ~ClientListener() = default;
    enum State { kConnecting = 0, kConnected = 1, kStreaming = 2, kDisconnected = 3, kError = 4 };
    virtual void on_state(State s, const std::string& message) = 0;
    virtual void on_video_config(const proto::VideoConfig& cfg) = 0;
    struct Stats {
        float fps = 0, mbps = 0, rtt_ms = 0, decode_ms = 0;
        uint32_t dropped = 0;
        bool udp = false;          // video arrives over UDP (Wi-Fi)
        uint32_t lost_frames = 0;  // UDP frames that couldn't be rebuilt (this interval)
    };
    virtual void on_stats(const Stats& s) = 0;
    // Wi-Fi, after the encrypted handshake: true if this device paired with the PC whose
    // public key (hex) this is. Called on the connection thread.
    virtual bool is_known_pc(const std::string& pc_key) = 0;
    // A PC this device doesn't know: show `code`; the user answers with confirm_pairing().
    virtual void on_pairing(const std::string& code, const std::string& pc_key) = 0;
    // From the Welcome, before kConnected: what the PC offers (proto::HostFeatures).
    virtual void on_host_features(uint32_t features) = 0;
    // Also from the Welcome: the version of this app that the PC hands out (proto::Welcome).
    virtual void on_app_offer(const std::string& version) = 0;
    // Replies to WindowListRequest / MoveWindow.
    virtual void on_window_list(const proto::WindowList& list) = 0;
    virtual void on_move_result(const proto::MoveWindowResult& result) = 0;
};

class Client {
public:
    explicit Client(ClientListener* listener) : listener_(listener) {}
    ~Client();

    // Non-blocking: connects on a background thread, reporting via the listener.
    // `identity` (this device's long-term key) turns on encryption: required over Wi-Fi.
    void connect(const std::string& host, uint16_t port, const proto::Hello& hello,
                 std::optional<noise::Key> identity);
    void disconnect();
    // The user compared the pairing code with the PC's (after on_pairing).
    void confirm_pairing(bool codes_match);

    // Surface lifecycle from the UI (nullptr when destroyed). Takes ownership of one reference.
    void set_surface(ANativeWindow* window);

    template <typename T>
    void send(const T& msg) {
        send_raw(proto::encode(msg));
    }

private:
    void run(std::string host, uint16_t port, proto::Hello hello, std::optional<noise::Key> identity);
    bool handshake(int fd, const noise::Key& identity, proto::FrameParser& parser, std::string& error);
    // After Welcome from a new PC: blocks until the user confirmed the code. False: cancelled.
    bool wait_for_pairing_confirmation();
    void handle(const proto::RawMessage& m);
    void on_frame(const proto::VideoFrame& f);
    void reconfigure_decoder_locked();
    void decoder_failed_locked();
    void say_bye_locked(int fd, const std::string& reason);  // state_mu_ held
    void send_raw(const std::vector<uint8_t>& data);
    void tick_stats();
    void request_keyframe();  // rate-limited, any thread

    // Video over UDP (Wi-Fi): own socket and thread; the control connection stays on TCP.
    void open_udp_socket(proto::Hello& hello);
    void start_udp(const proto::VideoTransport& t);
    void stop_udp();
    void udp_loop(udp::Key key);
    int udp_fd_ = -1;
    std::thread udp_thread_;
    std::atomic<bool> udp_on_{false};
    std::atomic<uint32_t> udp_lost_{0}, udp_recovered_{0};  // since the last stats message
    std::atomic<uint32_t> decoder_restarts_{0};              // likewise
    std::atomic<uint64_t> video_config_us_{0};  // when the latest VideoConfig arrived

    ClientListener* listener_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int> sock_{-1};
    std::mutex send_mu_;  // also guards channel_ for sealing (nonce order == byte order)
    std::unique_ptr<noise::SecureChannel> channel_;
    std::string pairing_code_;

    std::mutex state_mu_;  // pairing and socket publication/shutdown
    std::condition_variable pair_cv_;
    bool need_confirmation_ = false;
    int pair_decision_ = -1;  // -1 pending, 0 cancelled, 1 codes match

    std::mutex dec_mu_;  // guards decoder_, window_, config_
    Decoder decoder_;
    ANativeWindow* window_ = nullptr;
    proto::VideoConfig config_;
    std::vector<proto::DecodeLimit> decode_limits_;  // this device's, from the Hello
    bool have_config_ = false;
    bool decoder_failed_ = false;  // reported once by run(), after cleanup
    uint64_t decoder_restart_us_ = 0;  // when a broken decoder was last replaced (0: never)
    static constexpr uint64_t kDecoderRestartUs = 10000000;  // breaking again within this: give up
    uint16_t sdk_int_ = 0;

    // Stats (receive thread only).
    uint64_t stats_start_us_ = 0, last_ping_us_ = 0;
    std::atomic<uint64_t> bytes_{0};  // TCP and UDP
    std::atomic<float> rtt_ms_{0};
    std::atomic<uint64_t> last_key_request_us_{0};
};

}  // namespace dm
