// One connected device: handshake, its virtual monitor, the video stream and
// its input. Runs a receive thread and a video thread.
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "display/virtual_display.h"
#include "session/approval.h"
#include "dm/noise.h"
#include "dm/protocol.h"
#include "encode/encoder.h"
#include "input/input_injector.h"
#include "transport/connection.h"
#include "transport/udp_sender.h"

namespace dm {

class WindowMover;

struct HostOptions {
    uint16_t port = proto::kDefaultPort;
    std::optional<bool> allow_wifi;     // unset: use the saved setting (default off)
    bool adb = true;
    bool adb_auto_launch = true;
    std::optional<bool> adb_auto_install;  // unset: use the saved setting (default on)
    std::optional<proto::DisplayMode> force_mode;  // overrides the device preference
    std::optional<proto::Codec> codec;  // force a codec
    EncoderBackend backend = EncoderBackend::Auto;
    uint32_t bitrate_kbps = 0;          // 0 = auto
    uint32_t max_fps = 120;
    float resolution_scale = 1.0f;      // virtual monitor size relative to the device panel
    bool inject_input = true;           // false: log input instead of injecting (testing)
    // --codec/--bitrate/--fps/--scale given: they win over the app's settings.
    bool stream_from_cli = false;
    // Saved screen position for a device (by its device id); set by the Host.
    std::function<Placement(const std::string& device_id)> placement_for;
    // Set by the Host. A device was accepted: end its other sessions first (a phone that
    // switched from Wi-Fi to USB must not get a second virtual monitor). Returns once they
    // have released their monitors.
    std::function<void(uint32_t session_id, const std::string& device_id)> claim_device;
    // Set by the Host. A session found no usable encoder on its GPU (`adapter_luid`)...
    std::function<void(const std::string& device_name, const std::string& gpu, uint64_t adapter_luid,
                       const EncoderProblem& problem)>
        on_no_encoder;
    // ...and when every GPU of this PC is known to have none, devices are turned away at once,
    // before a virtual monitor is created.
    std::function<std::optional<EncoderProblem>()> known_no_encoder;
    PressureCurve pen_curve;            // shaping applied to pen pressure
    // Moves PC windows onto the device's screen (set by the Host; null: no such feature).
    WindowMover* windows = nullptr;
    // Automated tests: own data folder and control pipe, local connections count as
    // Wi-Fi (encrypted, need approval) and new pairings are approved automatically.
    bool test_mode = false;
    // Tests: frames keep coming (a blank picture until the screen delivers one), so tests
    // work with the monitors off. Implied by test_mode.
    bool test_frames = false;
    // Tests: every device acts as if its decoders played at most this, whatever it says
    // (codec ignored). Shows the smaller picture and its notice on any device.
    std::optional<proto::DecodeLimit> test_decode_limit;
};

// Where the engine keeps settings, trusted devices and its identity key.
std::filesystem::path host_data_dir(const HostOptions& opts);

// Snapshot for the control API / UI.
struct SessionStatus {
    uint32_t id = 0;
    std::string device_name, model, peer;
    bool usb = false;
    bool streaming = false;
    proto::DisplayMode mode = proto::DisplayMode::Extend;
    proto::Codec codec = proto::Codec::HEVC;
    uint32_t width = 0, height = 0, fps = 0, bitrate_kbps = 0;
    std::string encoder, adapter, monitor;  // monitor: GDI name
    RectI monitor_rect;
    bool has_pen = false;
    bool udp = false;  // video over UDP (Wi-Fi)
    Placement placement = Placement::Right;
    std::string app_version;    // empty: before 0.7.1
    bool app_outdated = false;  // older than this PC's, and it doesn't say so itself: the user has to
    // Live, updated once per second.
    double sent_fps = 0, mbps = 0, work_ms = 0, client_decode_ms = 0;
    uint32_t client_dropped = 0;
    uint32_t udp_lost_frames = 0, udp_recovered_shards = 0;  // last stats interval
};

class Session {
public:
    // `identity`: this PC's long-term key for encrypted Wi-Fi connections.
    Session(uint32_t id, std::unique_ptr<Connection> conn, const HostOptions& opts, VirtualDisplayManager& vdm,
            ApprovalBroker& approvals, const noise::KeyPair& identity);
    ~Session();

    void start();
    void stop();
    bool finished() const { return finished_; }
    uint32_t id() const { return id_; }
    std::string device_name() const;
    SessionStatus status() const;
    void set_pressure_curve(const PressureCurve& c) { input_.set_pressure_curve(c); }
    // Picture settings from the app (codec, bitrate, fps cap, scale); restarts the video.
    void set_stream_options(const HostOptions& o);
    // Where the extended screen sits (moved right away).
    void set_placement(Placement p);
    std::string device_id() const;
    // Ends the session from the PC side, telling the device why.
    void kick(const std::string& reason);

private:
    void receive_loop();
    void video_loop();
    bool handle_hello(const proto::Hello& h);
    // Wi-Fi: one handshake message from the device. False ends the session.
    bool handshake_step(const proto::RawMessage& m);
    // Wi-Fi: move video to UDP if the device offered a port (only over an encrypted connection).
    void start_udp(uint16_t port);
    std::optional<std::pair<uint32_t, uint32_t>> take_invalidate();
    void handle(const proto::RawMessage& m);
    bool log_input(const proto::RawMessage& m);
    // WindowListRequest / MoveWindow from the device.
    void handle_windows(const proto::RawMessage& m);
    // False: video can't start (yet). `no_encoder`: and never will on this GPU (see pipe.problem()).
    bool setup_pipeline(class VideoPipeline& pipe, bool& no_encoder);
    std::vector<proto::Codec> codec_order() const;
    proto::DisplayMode effective_mode(proto::DisplayMode requested) const;
    template <typename T>
    bool send(const T& msg) {
        return send_frame(proto::encode(msg));
    }
    bool send_frame(const std::vector<uint8_t>& frame);
    // Why this session ends, for the log. The first reason counts: what follows is a consequence.
    void set_end_reason(const std::string& reason);
    void log_summary(uint64_t now);  // receive thread

    const uint32_t id_;
    std::unique_ptr<Connection> conn_;
    HostOptions opts_;
    const bool usb_;  // adb over USB (loopback): trusted; everything else is Wi-Fi
    VirtualDisplayManager& vdm_;
    ApprovalBroker& approvals_;
    InputInjector input_;

    // Wi-Fi encryption. The channel exists once the handshake is done; send_mu_ keeps the
    // nonce order equal to the byte order on the wire (several threads send).
    const noise::KeyPair& identity_;
    std::unique_ptr<noise::HandshakeXX> handshake_;
    std::unique_ptr<noise::SecureChannel> channel_;
    std::mutex send_mu_;
    std::string device_key_;    // hex public key of the device (Wi-Fi)
    std::string pairing_code_;  // shown on both screens for a new pairing

    // Video over UDP (video thread sends; the receive thread can switch it off).
    std::unique_ptr<UdpSender> udp_;
    std::atomic<bool> udp_active_{false};
    // Parity share, adapted to the loss the device reports: up while frames get lost,
    // back down after a clean stretch.
    static constexpr int kFecPercent = 20, kFecMax = 100;
    // Frames the device lost (InvalidateFrames, low 32 bits); the video thread repairs them.
    std::mutex invalidate_mu_;
    std::optional<std::pair<uint32_t, uint32_t>> invalidate_;
    std::atomic<int> fec_percent_{kFecPercent};
    int clean_stats_ = 0;  // consecutive stats intervals without losses or repairs

    mutable std::mutex mu_;
    proto::Hello hello_;
    proto::ClientSettings settings_;
    Placement placement_ = Placement::Right;
    std::string end_reason_;
    bool have_monitor_ = false;

    std::thread recv_thread_, video_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::atomic<bool> force_keyframe_{true};
    std::atomic<bool> reconfigure_{false};

    // Once a minute and at the end, the log says how the stream went.
    static constexpr uint64_t kSummaryUs = 60'000'000;
    struct Summary {
        uint64_t start_us = 0, decode_us = 0;
        uint32_t shown = 0, dropped = 0, lost = 0, rebuilt = 0;
    };
    Summary summary_;  // receive thread: what the device reports
    std::atomic<uint32_t> summary_sent_{0};
    std::atomic<uint64_t> summary_bytes_{0}, summary_work_us_{0};  // video thread adds
    uint64_t start_us_ = 0;

    mutable std::mutex status_mu_;
    SessionStatus status_;
};

}  // namespace dm
