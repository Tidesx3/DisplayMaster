#include "session/host.h"
#include "transport/apk_server.h"

#include <algorithm>
#include <chrono>
#include <thread>

#include <winsock2.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>
#include <dxgi.h>

#include "core/json.h"
#include "core/log.h"
#include "core/win.h"

namespace dm {

namespace {

const char* mode_name(proto::DisplayMode m) {
    switch (m) {
        case proto::DisplayMode::Extend: return "extend";
        case proto::DisplayMode::Mirror: return "mirror";
        case proto::DisplayMode::Tablet: return "tablet";
    }
    return "?";
}

bool is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION e{};
    DWORD len = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &len) && e.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

std::string error_json(const char* message) {
    json::Writer w;
    return w.begin_object().field("ok", false).field("error", message).end_object().str();
}

std::string ok_json() {
    json::Writer w;
    return w.begin_object().field("ok", true).end_object().str();
}

}  // namespace

std::vector<std::string> lan_ipv4_addresses() {
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf(size);
    const ULONG flags =
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG r = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    if (r == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        r = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    }
    if (r != NO_ERROR) return {};

    // Hyper-V, WSL, VirtualBox and VMware adapters are up too but lead nowhere; the
    // adapter(s) with a default gateway are the ones on the real network. Windows'
    // preferred route (lowest metric) comes first. Without any gateway (e.g. a router
    // with no internet), fall back to every address.
    struct Candidate {
        std::string ip;
        bool gateway;
        ULONG metric;
    };
    std::vector<Candidate> all;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            char ip[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
            if (std::string(ip).rfind("169.254.", 0) == 0) continue;  // link-local
            all.push_back({ip, a->FirstGatewayAddress != nullptr, a->Ipv4Metric});
        }
    }
    const bool any_gateway = std::any_of(all.begin(), all.end(), [](const Candidate& c) { return c.gateway; });
    std::stable_sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.metric < b.metric; });
    std::vector<std::string> out;
    for (const auto& c : all)
        if (c.gateway || !any_gateway) out.push_back(c.ip);
    return out;
}

std::filesystem::path host_data_dir(const HostOptions& opts) {
    if (opts.test_mode) return std::filesystem::temp_directory_path() / L"DisplayMaster-test";
    return Config::default_path().parent_path();
}

namespace {

const char* codec_setting(const std::optional<proto::Codec>& c) {
    if (!c) return "auto";
    switch (*c) {
        case proto::Codec::H264: return "h264";
        case proto::Codec::HEVC: return "hevc";
        case proto::Codec::AV1: return "av1";
    }
    return "auto";
}

std::optional<proto::Codec> codec_from_setting(const std::string& s) {
    if (s == "h264") return proto::Codec::H264;
    if (s == "hevc") return proto::Codec::HEVC;
    if (s == "av1") return proto::Codec::AV1;
    return std::nullopt;
}

}  // namespace

void Host::load_stream_options() {
    if (opts_.stream_from_cli) return;
    opts_.codec = codec_from_setting(config_.get_string("codec", "auto"));
    opts_.bitrate_kbps = static_cast<uint32_t>(std::clamp(config_.get_float("bitrate_kbps", 0), 0.0f, 300000.0f));
    opts_.max_fps = static_cast<uint32_t>(std::clamp(config_.get_float("max_fps", 120), 24.0f, 240.0f));
    opts_.resolution_scale = std::clamp(config_.get_float("scale", 1.0f), 0.25f, 2.0f);
}

Host::Host(const HostOptions& opts) : opts_(opts), vdm_(std::make_unique<MttVddProvider>()) {
    allow_wifi_ = opts_.allow_wifi.value_or(config_.get_bool("wifi", false));
    opts_.adb_auto_install = opts_.adb_auto_install.value_or(config_.get_bool("adb_auto_install", true));
    opts_.pen_curve = {config_.get_float("pen_min", 0.0f), config_.get_float("pen_max", 1.0f),
                       config_.get_float("pen_gamma", 1.0f)};
    load_stream_options();
    opts_.windows = &windows_;
    opts_.placement_for = [this](const std::string& device_id) {
        return placement_from_name(config_.get_string("place." + device_id, "right")).value_or(Placement::Right);
    };
    opts_.claim_device = [this](uint32_t id, const std::string& device_id) { end_other_sessions(id, device_id); };
    opts_.on_no_encoder = [this](const std::string& device, const std::string& gpu, uint64_t luid,
                                 const EncoderProblem& problem) { note_no_encoder(device, gpu, luid, problem); };
    opts_.known_no_encoder = [this] { return known_no_encoder(); };
}

void Host::end_other_sessions(uint32_t keep_id, const std::string& device_id) {
    std::vector<uint32_t> ending;
    {
        std::lock_guard lock(mu_);
        for (const auto& [id, s] : sessions_) {
            if (id == keep_id || s->finished() || s->device_id() != device_id) continue;
            DM_LOGI("Session %u: same device connected again (session %u) - ending this one", id, keep_id);
            s->kick("Connected again from this device");
            ending.push_back(id);
        }
    }
    // Until they released their virtual monitors, so the new session reuses the slot instead
    // of reloading the driver with two. Bounded: a stuck session must not block this one.
    for (int i = 0; i < 100 && !ending.empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::lock_guard lock(mu_);
        std::erase_if(ending, [&](uint32_t id) {
            const auto it = sessions_.find(id);
            return it == sessions_.end() || it->second->finished();
        });
    }
}

void Host::note_no_encoder(const std::string& device_name, const std::string& gpu, uint64_t adapter_luid,
                           const EncoderProblem& problem) {
    std::lock_guard lock(video_error_mu_);
    video_error_ = VideoError{++video_error_seq_, device_name, gpu, problem};
    if (adapter_luid) no_encoder_gpus_[adapter_luid] = problem;
}

std::optional<EncoderProblem> Host::known_no_encoder() {
    std::lock_guard lock(video_error_mu_);
    if (no_encoder_gpus_.empty()) return std::nullopt;
    // Only when every GPU is known to have none: the next session might use another one.
    // (A driver update gives the GPU a new LUID, so it gets tried again.)
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return std::nullopt;
    std::optional<EncoderProblem> found;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        constexpr UINT kVendorMicrosoft = 0x1414;  // Basic Render Driver: never captures a monitor
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || desc.VendorId == kVendorMicrosoft) continue;
        const uint64_t luid =
            (static_cast<uint64_t>(static_cast<uint32_t>(desc.AdapterLuid.HighPart)) << 32) | desc.AdapterLuid.LowPart;
        const auto it = no_encoder_gpus_.find(luid);
        if (it == no_encoder_gpus_.end()) return std::nullopt;
        if (!found) found = it->second;
    }
    return found;
}

Host::~Host() {
    stop();
}

bool Host::start_listening() {
    return server_.start(opts_.port, allow_wifi_, [this](std::unique_ptr<Connection> c) {
        std::lock_guard lock(mu_);
        const uint32_t id = next_id_++;
        auto s = std::make_unique<Session>(id, std::move(c), opts_, vdm_, approvals_, identity_);
        s->start();
        sessions_.emplace(id, std::move(s));
    });
}

bool Host::start() {
    vdm_.prepare();
    if (!start_listening()) return false;
    update_advertising();
    if (opts_.adb) adb_.start(opts_.port, opts_.adb_auto_launch, opts_.adb_auto_install.value_or(true));
    // Test engines (--test-mode, --no-input) leave the shortcut to the installed one.
    if (!opts_.test_mode && opts_.inject_input && config_.get_bool("window_hotkey", true)) windows_.start_hotkey();
    const std::wstring pipe = opts_.test_mode ? std::wstring(ControlServer::kPipeName) + L".Test" : ControlServer::kPipeName;
    if (!control_.start([this](const std::string& req) { return handle_control(req); }, pipe))
        DM_LOGW("Control API unavailable - the DisplayMaster app can't show status");
    return true;
}

void Host::update_advertising() {
    if (!allow_wifi_) {
        mdns_.stop();
        return;
    }
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD len = ARRAYSIZE(name);
    GetComputerNameW(name, &len);
    const auto addresses = lan_ipv4_addresses();  // best route first
    mdns_.start(opts_.port, name, addresses.empty() ? std::string() : addresses.front());
}

void Host::stop() {
    windows_.stop_hotkey();
    mdns_.stop();
    control_.stop();
    adb_.stop();
    server_.stop();
    std::map<uint32_t, std::unique_ptr<Session>> sessions;
    {
        std::lock_guard lock(mu_);
        sessions.swap(sessions_);
    }
    sessions.clear();  // joins each session's threads
}

void Host::reap() {
    std::lock_guard lock(mu_);
    std::erase_if(sessions_, [](const auto& kv) { return kv.second->finished(); });
}

std::vector<RectI> Host::device_screens() {
    std::vector<RectI> out;
    std::lock_guard lock(mu_);
    for (const auto& [id, s] : sessions_) {
        if (s->finished()) continue;
        const auto st = s->status();
        if (st.streaming && st.mode == proto::DisplayMode::Extend && st.monitor_rect.w > 0)
            out.push_back(st.monitor_rect);
    }
    return out;
}

size_t Host::session_count() {
    std::lock_guard lock(mu_);
    return sessions_.size();
}

std::string Host::handle_control(const std::string& request) {
    const auto cmd = json::get_string(request, "cmd").value_or("");
    if (cmd == "status") return status_json();
    if (cmd == "disconnect") {
        const auto id = static_cast<uint32_t>(json::get_int(request, "id").value_or(0));
        std::lock_guard lock(mu_);
        auto it = sessions_.find(id);
        if (it == sessions_.end()) return error_json("no such session");
        it->second->kick("Disconnected from the PC");
        return ok_json();
    }
    if (cmd == "set_wifi") {
        const bool enabled = json::get_bool(request, "enabled").value_or(false);
        config_.set_bool("wifi", enabled);
        if (enabled != allow_wifi_) {
            allow_wifi_ = enabled;
            server_.stop();  // existing sessions keep their own sockets
            if (!start_listening()) return error_json("port in use");
            update_advertising();
            DM_LOGI("Wi-Fi connections %s", enabled ? "enabled" : "disabled");
        }
        return ok_json();
    }
    if (cmd == "approve") {
        const auto id = static_cast<uint32_t>(json::get_int(request, "id").value_or(0));
        const bool allow = json::get_bool(request, "allow").value_or(false);
        const bool remember = json::get_bool(request, "remember").value_or(true);
        return approvals_.decide(id, allow, remember) ? ok_json() : error_json("no such request");
    }
    if (cmd == "forget_device") {
        approvals_.forget(json::get_string(request, "device_id").value_or(""));
        return ok_json();
    }
    if (cmd == "set_position") {
        // Where a device's extended screen sits: "right", "left", "above", "below" (saved per device).
        const auto id = static_cast<uint32_t>(json::get_int(request, "id").value_or(0));
        const auto p = placement_from_name(json::get_string(request, "position").value_or(""));
        if (!p) return error_json("position must be right, left, above or below");
        std::lock_guard lock(mu_);
        auto it = sessions_.find(id);
        if (it == sessions_.end()) return error_json("no such session");
        const auto device = it->second->device_id();
        if (!device.empty()) config_.set_string("place." + device, placement_name(*p));
        it->second->set_placement(*p);
        return ok_json();
    }
    if (cmd == "set_stream") {
        // Picture settings: bitrate_kbps (0 = automatic), max_fps, scale (virtual screen size
        // relative to the device), codec ("auto", "hevc", "h264", "av1").
        if (opts_.stream_from_cli) return error_json("set on the engine command line");
        const auto num = [&](const char* key, double fallback) { return json::get_number(request, key).value_or(fallback); };
        config_.set_float("bitrate_kbps", static_cast<float>(std::clamp(num("bitrate_kbps", 0), 0.0, 300000.0)));
        config_.set_float("max_fps", static_cast<float>(std::clamp(num("max_fps", 120), 24.0, 240.0)));
        config_.set_float("scale", static_cast<float>(std::clamp(num("scale", 1), 0.25, 2.0)));
        config_.set_string("codec", codec_setting(codec_from_setting(json::get_string(request, "codec").value_or("auto"))));
        std::lock_guard lock(mu_);
        load_stream_options();
        for (auto& [id, s] : sessions_) s->set_stream_options(opts_);  // running streams restart with them
        DM_LOGI("Picture settings: %s, %u kbps (0 = auto), up to %u fps, scale %.2f", codec_setting(opts_.codec),
                opts_.bitrate_kbps, opts_.max_fps, opts_.resolution_scale);
        return ok_json();
    }
    if (cmd == "set_pen") {
        // Pressure below `min` is ignored, `max` and above is full pressure, gamma shapes the rest.
        auto num = [&](const char* key, double fallback) {
            const auto v = json::get_number(request, key);
            return static_cast<float>(v.value_or(fallback));
        };
        PressureCurve c{num("min", 0), num("max", 1), num("gamma", 1)};
        c.min_in = std::clamp(c.min_in, 0.0f, 0.9f);
        c.max_in = std::clamp(c.max_in, c.min_in + 0.05f, 1.0f);
        c.gamma = std::clamp(c.gamma, 0.2f, 5.0f);
        config_.set_float("pen_min", c.min_in);
        config_.set_float("pen_max", c.max_in);
        config_.set_float("pen_gamma", c.gamma);
        std::lock_guard lock(mu_);
        opts_.pen_curve = c;  // new sessions
        for (auto& [id, s] : sessions_) s->set_pressure_curve(c);
        return ok_json();
    }
    if (cmd == "set_window_hotkey") {
        // Ctrl+Alt+Win+Right sends the active window to the devices in turn.
        const bool enabled = json::get_bool(request, "enabled").value_or(true);
        config_.set_bool("window_hotkey", enabled);
        if (!enabled) windows_.stop_hotkey();
        else if (!opts_.test_mode && opts_.inject_input && !windows_.hotkey_active() && !windows_.start_hotkey())
            return error_json("shortcut in use by another app");
        return ok_json();
    }
    if (cmd == "set_adb_auto_install") {
        // Whether a USB device gets the bundled DisplayMaster app installed on connect.
        const bool enabled = json::get_bool(request, "enabled").value_or(true);
        config_.set_bool("adb_auto_install", enabled);
        {
            std::lock_guard lock(mu_);
            opts_.adb_auto_install = enabled;
        }
        adb_.set_auto_install(enabled);
        DM_LOGI("App auto-install on USB connect %s", enabled ? "enabled" : "disabled");
        return ok_json();
    }
    if (cmd == "shutdown") {
        DM_LOGI("Shutdown requested by the DisplayMaster app");
        if (on_shutdown_requested) on_shutdown_requested();
        return ok_json();
    }
    return error_json("unknown command");
}

std::string Host::status_json() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD len = ARRAYSIZE(name);
    GetComputerNameW(name, &len);

    json::Writer w;
    w.begin_object().field("ok", true).field("version", DM_VERSION);
    w.key("host").begin_object();
    w.field("name", to_utf8(name)).field("port", static_cast<int>(opts_.port)).field("wifi", allow_wifi_);
    w.field("window_hotkey", config_.get_bool("window_hotkey", true)).field("window_hotkey_active", windows_.hotkey_active());
    PressureCurve pen;
    HostOptions stream;
    {
        std::lock_guard lock(mu_);  // set_pen / set_stream / set_adb_auto_install write them under this lock
        pen = opts_.pen_curve;
        stream = opts_;
    }
    w.field("adb_auto_install", stream.adb_auto_install.value_or(true));
    w.key("stream")
        .begin_object()
        .field("codec", codec_setting(stream.codec))
        .field("bitrate_kbps", stream.bitrate_kbps)
        .field("max_fps", stream.max_fps)
        .field("scale", static_cast<double>(stream.resolution_scale))
        .field("locked", stream.stream_from_cli)
        .end_object();
    w.key("pen")
        .begin_object()
        .field("min", static_cast<double>(pen.min_in))
        .field("max", static_cast<double>(pen.max_in))
        .field("gamma", static_cast<double>(pen.gamma))
        .end_object();
    std::error_code ec;
    w.field("elevated", is_elevated()).field("vdd", vdm_.available()).field("adb", !adb_.adb_path().empty());
    // Phones download the Android app from http://<address>:<port><apk_path> (Wi-Fi on).
    w.field("apk_path", std::filesystem::exists(bundled_apk_path(), ec) ? apk_url_path() : std::string());
    w.key("addresses").begin_array();
    for (const auto& a : lan_ipv4_addresses()) w.value(a);
    w.end_array();
    const auto adb = adb_.devices();
    w.key("adb_ready").begin_array();
    for (const auto& s : adb.ready) w.value(s);
    w.end_array();
    w.key("adb_unauthorized").begin_array();
    for (const auto& s : adb.unauthorized) w.value(s);
    w.end_array();
    w.end_object();

    w.key("pending").begin_array();
    for (const auto& p : approvals_.pending())
        w.begin_object()
            .field("id", p.session_id)
            .field("name", p.name)
            .field("model", p.model)
            .field("address", p.address)
            .field("code", p.code)
            .end_object();
    w.end_array();

    w.key("trusted").begin_array();
    // "device_id" is the device's public key (see ApprovalBroker); the app passes it back to forget.
    for (const auto& [device_key, device_name] : approvals_.trusted())
        w.begin_object().field("device_id", device_key).field("name", device_name).end_object();
    w.end_array();

    bool any_streaming = false;
    w.key("sessions").begin_array();
    std::lock_guard lock(mu_);
    for (const auto& [id, s] : sessions_) {
        if (s->finished()) continue;
        const auto st = s->status();
        if (st.id == 0) continue;  // still in handshake / waiting for approval
        any_streaming = any_streaming || st.streaming;
        w.begin_object()
            .field("id", st.id)
            .field("name", st.device_name)
            .field("model", st.model)
            .field("transport", st.usb ? "usb" : "wifi")
            .field("udp", st.udp)
            .field("position", placement_name(st.placement))
            .field("udp_lost_frames", st.udp_lost_frames)
            .field("streaming", st.streaming)
            .field("mode", mode_name(st.mode))
            .field("codec", codec_name(st.codec))
            .field("width", st.width)
            .field("height", st.height)
            .field("fps", st.fps)
            .field("bitrate_kbps", st.bitrate_kbps)
            .field("encoder", st.encoder)
            .field("gpu", st.adapter)
            .field("monitor", st.monitor)
            .field("pen", st.has_pen)
            .field("app_version", st.app_version)
            .field("app_outdated", st.app_outdated)
            .field("sent_fps", st.sent_fps)
            .field("mbps", st.mbps)
            .field("encode_ms", st.work_ms)
            .field("decode_ms", st.client_decode_ms)
            .field("dropped", st.client_dropped);
        w.key("rect")
            .begin_object()
            .field("x", st.monitor_rect.x)
            .field("y", st.monitor_rect.y)
            .field("w", st.monitor_rect.w)
            .field("h", st.monitor_rect.h)
            .end_object();
        w.end_object();
    }
    w.end_array();

    // Why video couldn't start (no encoder). Gone once any device streams.
    {
        std::lock_guard elock(video_error_mu_);
        if (any_streaming) video_error_.reset();
        if (video_error_)
            w.key("video_error")
                .begin_object()
                .field("id", video_error_->id)
                .field("device", video_error_->device)
                .field("gpu", video_error_->gpu)
                .field("code", video_error_->problem.code)
                .field("detail", video_error_->problem.detail)
                .end_object();
    }
    // The app couldn't be installed on a USB device. Gone once it worked there.
    if (adb.install_error)
        w.key("app_install_error")
            .begin_object()
            .field("id", adb.install_error->id)
            .field("device", adb.install_error->device)
            .field("code", adb.install_error->code)
            .field("detail", adb.install_error->detail)
            .end_object();
    return w.end_object().str();
}

}  // namespace dm
