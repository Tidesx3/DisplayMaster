#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/config.h"
#include "display/virtual_display.h"
#include "ipc/control_server.h"
#include "session/session.h"
#include "session/approval.h"
#include "session/identity.h"
#include "transport/adb.h"
#include "transport/mdns.h"
#include "transport/connection.h"
#include "window/window_mover.h"

namespace dm {

class Host {
public:
    explicit Host(const HostOptions& opts);
    ~Host();
    bool start();
    void stop();
    // Drops finished sessions; call periodically.
    void reap();
    size_t session_count();

    // Control API (JSON in, JSON out); see docs/control-api.md.
    std::string handle_control(const std::string& request);

    // Called (on a control thread) when the UI asks the engine to exit.
    std::function<void()> on_shutdown_requested;

private:
    bool start_listening();
    // Saved picture settings (host.ini) into opts_; command-line flags win.
    void load_stream_options();
    void update_advertising();
    std::string status_json();
    // Screens of the devices that extend the desktop, in connection order.
    std::vector<RectI> device_screens();
    // Ends the other sessions of `device_id` and waits (briefly) until they're gone.
    void end_other_sessions(uint32_t keep_id, const std::string& device_id);
    // "No encoder" results (see HostOptions::on_no_encoder / known_no_encoder).
    void note_no_encoder(const std::string& device_name, const std::string& gpu, uint64_t adapter_luid,
                         const EncoderProblem& problem);
    std::optional<EncoderProblem> known_no_encoder();

    HostOptions opts_;
    Config config_{host_data_dir(opts_) / L"host.ini"};
    bool allow_wifi_ = false;
    VirtualDisplayManager vdm_;
    TcpServer server_;
    AdbManager adb_;
    ControlServer control_;
    ApprovalBroker approvals_{host_data_dir(opts_) / L"trusted_devices.txt"};
    const noise::KeyPair identity_ = load_or_create_identity(host_data_dir(opts_) / L"identity.key");
    MdnsAdvertiser mdns_;
    // Declared before sessions_: sessions use it until they are gone.
    WindowMover windows_{[this] { return device_screens(); }};
    std::mutex mu_;
    std::map<uint32_t, std::unique_ptr<Session>> sessions_;
    uint32_t next_id_ = 1;

    // Video that couldn't start for lack of an encoder: shown in the app until a device streams.
    struct VideoError {
        uint32_t id = 0;  // new error, new id (the app notifies once per id)
        std::string device, gpu;
        EncoderProblem problem;
    };
    std::mutex video_error_mu_;
    std::optional<VideoError> video_error_;
    uint32_t video_error_seq_ = 0;
    std::map<uint64_t, EncoderProblem> no_encoder_gpus_;  // adapter LUID -> why
};

// IPv4 addresses devices on the LAN can reach (adapters with a default gateway, so no
// Hyper-V / VM adapters), best route first. Shown in the UI for Wi-Fi setup.
std::vector<std::string> lan_ipv4_addresses();

}  // namespace dm
