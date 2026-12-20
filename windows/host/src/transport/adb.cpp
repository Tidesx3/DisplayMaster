#include "transport/adb.h"
#include "transport/apk_server.h"

#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <vector>

#include "core/log.h"
#include "core/version.h"
#include "core/win.h"

namespace dm {

namespace fs = std::filesystem;

constexpr const char* kAppPackage = "com.displaymaster.client";
constexpr const char* kAppComponent = "com.displaymaster.client/.MainActivity";

std::wstring AdbManager::find_adb() {
    std::vector<fs::path> candidates;
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    candidates.push_back(fs::path(exe).parent_path() / L"platform-tools" / L"adb.exe");  // bundled
    for (const wchar_t* var : {L"ANDROID_HOME", L"ANDROID_SDK_ROOT"}) {
        wchar_t buf[MAX_PATH];
        if (GetEnvironmentVariableW(var, buf, MAX_PATH)) candidates.push_back(fs::path(buf) / L"platform-tools" / L"adb.exe");
    }
    wchar_t local[MAX_PATH];
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
        candidates.push_back(fs::path(local) / L"Android" / L"Sdk" / L"platform-tools" / L"adb.exe");
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec)) return c.wstring();
    }
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, found, nullptr)) return found;
    return {};
}

int AdbManager::run(const std::wstring& cmdline, std::string& output, uint32_t timeout_ms) {
    output.clear();
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    UniqueHandle read_end(rd), write_end(wr);
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    // adb may fork its long-lived server from this child, and that server keeps whatever
    // the child inherited. Hand over only the output pipe: an inherited listening socket
    // would keep the engine's port open and hang its shutdown.
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<uint8_t> attr_buf(attr_size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) return -1;
    HANDLE inherit[] = {wr};
    const bool listed =
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = wr;
    si.StartupInfo.hStdError = wr;
    si.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdline;
    const BOOL created = listed && CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                                 CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                                                 &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    if (!created) return -1;
    UniqueHandle proc(pi.hProcess), thread(pi.hThread);
    write_end.reset();  // so ReadFile sees EOF when the child exits

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char buf[4096];
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail) {
            DWORD n = 0;
            if (ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &n, nullptr) && n) output.append(buf, n);
            continue;
        }
        if (WaitForSingleObject(proc.get(), 20) == WAIT_OBJECT_0) {
            DWORD n = 0;
            while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail &&
                   ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &n, nullptr) && n)
                output.append(buf, n);
            break;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            TerminateProcess(proc.get(), 1);
            return -1;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(proc.get(), &code);
    return static_cast<int>(code);
}

bool AdbManager::start(uint16_t port, bool auto_launch_app, bool auto_install_app) {
    adb_ = find_adb();
    if (adb_.empty()) {
        DM_LOGW("adb.exe not found - USB (ADB) connections disabled");
        return false;
    }
    DM_LOGI("ADB: %s", to_utf8(adb_).c_str());
    port_ = port;
    auto_launch_ = auto_launch_app;
    auto_install_ = auto_install_app;
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return true;
}

namespace {

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

}  // namespace

InstallProblem classify_install_failure(int exit_code, const std::string& output) {
    const auto has = [&](const char* text) { return output.find(text) != std::string::npos; };
    if (has("INSTALL_FAILED_UPDATE_INCOMPATIBLE")) return {"other_key", false};
    // "Install via USB" is off (Xiaomi), the device's owner forbids it, Play Protect or the user said no.
    if (has("INSTALL_FAILED_USER_RESTRICTED") || has("INSTALL_FAILED_VERIFICATION_FAILURE") || has("INSTALL_FAILED_ABORTED"))
        return {"blocked", false};
    if (has("INSTALL_FAILED_INSUFFICIENT_STORAGE") || has("not enough space")) return {"storage", false};
    if (has("INSTALL_FAILED_OLDER_SDK")) return {"old_android", false};
    // Stopped after the time limit: the device shows a question that nobody answered.
    if (exit_code < 0 && !has("Failure [")) return {"no_answer", false};
    return {"failed", true};
}

std::string install_failure_detail(const std::string& output, const std::string& serial) {
    std::string line;
    if (const auto at = output.rfind("Failure ["); at != std::string::npos) {
        line = output.substr(at, output.find_first_of("\r\n", at) - at);
    } else {
        std::istringstream lines(output);
        for (std::string l; std::getline(lines, l);)
            if (l = trimmed(l); !l.empty() && l.find("Performing") == std::string::npos) line = l;
    }
    const auto replace = [&line](const std::string& what, const std::string& with) {
        for (size_t at = 0; !what.empty() && (at = line.find(what, at)) != std::string::npos; at += with.size())
            line.replace(at, what.size(), with);
    };
    replace(to_utf8(bundled_apk_path().wstring()), "DisplayMaster.apk");
    replace(serial, "(device)");
    return line.empty() ? "no output from adb" : line.substr(0, 300);
}

std::string AdbManager::device_name(const std::wstring& adb, const std::wstring& serial) {
    std::string out;
    if (run(adb + L" -s " + serial + L" shell settings get global device_name", out) == 0)
        if (const auto name = trimmed(out); !name.empty() && name != "null" && name.find('\n') == std::string::npos) return name;
    if (run(adb + L" -s " + serial + L" shell getprop ro.product.model", out) == 0)
        if (const auto model = trimmed(out); !model.empty()) return model;
    return to_utf8(serial);
}

// Device without the app, or with another version than this engine's: install the APK
// bundled next to the engine (android\DisplayMaster.apk), so the cable is all that's needed
// and PC updates reach the device too.
AdbManager::Install AdbManager::ensure_app_installed(const std::wstring& adb, const std::string& serial, bool last_try) {
    const std::wstring s = to_wide(serial);
    const auto forget_error = [&] {
        std::lock_guard lock(state_mu_);
        if (state_.install_error && state_.install_error->serial == serial) state_.install_error.reset();
    };
    std::string out;
    run(adb + L" -s " + s + L" shell dumpsys package " + to_wide(kAppPackage), out);
    const auto value = [&out](std::string_view key) -> std::string {
        const auto at = out.find(key);
        if (at == std::string::npos) return "";
        const auto begin = at + key.size();
        return out.substr(begin, out.find_first_of("\r\n ", begin) - begin);
    };
    const std::string installed = value("versionName=");
    const int64_t build = std::strtoll(value("versionCode=").c_str(), nullptr, 10);
    if (build >= app_build(DM_VERSION)) {
        // Newer: updated by a newer PC, or over Wi-Fi. Android refuses to go back anyway.
        if (build > app_build(DM_VERSION))
            DM_LOGI("ADB: the DisplayMaster app on %s is newer (%s) than this PC's (%s) - keeping it", serial.c_str(),
                    installed.c_str(), DM_VERSION);
        forget_error();
        return Install::NotNeeded;
    }

    const fs::path apk = bundled_apk_path();
    std::error_code ec;
    if (!fs::exists(apk, ec)) {
        DM_LOGW("ADB: %s doesn't have the DisplayMaster app and no APK is bundled", serial.c_str());
        return Install::NotNeeded;
    }
    if (installed.empty())
        DM_LOGI("ADB: installing the DisplayMaster app on %s", serial.c_str());
    else
        DM_LOGI("ADB: updating the DisplayMaster app on %s (%s -> %s)", serial.c_str(), installed.c_str(), DM_VERSION);
    const int code = run(adb + L" -s " + s + L" install -r \"" + apk.wstring() + L"\"", out, 120000);
    if (code == 0 && out.find("Failure [") == std::string::npos) {
        DM_LOGI("ADB: the DisplayMaster app on %s is now %s", serial.c_str(), DM_VERSION);
        forget_error();
        return Install::Done;
    }
    const InstallProblem problem = classify_install_failure(code, out);
    const std::string detail = install_failure_detail(out, serial);
    if (problem.retry && !last_try) {
        DM_LOGI("ADB: install on %s failed (%s) - trying again shortly", serial.c_str(), detail.c_str());
        return Install::Retry;
    }
    DM_LOGW("ADB: couldn't %s the DisplayMaster app on %s (%s): %s", installed.empty() ? "install" : "update",
            serial.c_str(), problem.code, detail.c_str());
    const std::string name = device_name(adb, s);
    std::lock_guard lock(state_mu_);
    state_.install_error = InstallError{++install_error_seq_, serial, name, problem.code, detail};
    return Install::Failed;
}

AdbManager::DeviceState AdbManager::devices() const {
    std::lock_guard lock(state_mu_);
    return state_;
}

void AdbManager::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

// One step per poll: waits for Android to start, then adb reverse, the app, and its start.
void AdbManager::set_up(const std::wstring& adb, const std::string& serial, Setup& d) {
    constexpr int kMaxBootPolls = 60;  // ~2 min, then try anyway
    constexpr int kMaxTries = 3;
    constexpr auto kRetryAfter = std::chrono::seconds(5);
    const std::wstring device = adb + L" -s " + to_wide(serial);
    std::string out;
    if (!d.reversed) {
        // adb sees a device before its Android is up; installing and starting apps fails until then.
        if (d.boot_polls < kMaxBootPolls &&
            (run(device + L" shell getprop sys.boot_completed", out) != 0 || trimmed(out) != "1")) {
            if (!d.boot_polls++) DM_LOGI("ADB: %s is still starting up - waiting for it", serial.c_str());
            return;
        }
        const std::wstring port = std::to_wstring(port_);
        if (run(device + L" reverse tcp:" + port + L" tcp:" + port, out) != 0) {
            DM_LOGW("ADB: reverse failed for %s: %s", serial.c_str(), out.c_str());
            return;
        }
        DM_LOGI("ADB: %s ready (reverse tcp:%u)", serial.c_str(), port_);
        d.reversed = true;
        d.check_app = auto_install_;
        d.launch = auto_launch_;
        if (!d.check_app) DM_LOGI("ADB: skipping the app check on %s (auto-install is off)", serial.c_str());
    }
    if (d.check_app && !auto_install_) d.check_app = false;  // switched off meanwhile
    if (d.check_app) {
        if (std::chrono::steady_clock::now() < d.next_try) return;
        const Install result = ensure_app_installed(adb, serial, ++d.tries >= kMaxTries);
        if (result == Install::Retry) {
            d.next_try = std::chrono::steady_clock::now() + kRetryAfter;
            return;
        }
        d.check_app = false;
        if (result == Install::Done) d.launch = auto_launch_;  // an update closes the running app
    }
    if (d.launch) {
        d.launch = false;
        run(device + L" shell am start -n " + to_wide(kAppComponent) + L" --ez com.displaymaster.extra.USB_CONNECT true", out);
    }
}

void AdbManager::loop() {
    const std::wstring adb = L"\"" + adb_ + L"\"";
    while (running_) {
        std::string out;
        if (run(adb + L" devices", out) == 0) {
            std::set<std::string> online, unauthorized;
            std::istringstream lines(out);
            std::string line;
            while (std::getline(lines, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const auto tab = line.find('\t');
                if (tab == std::string::npos) continue;
                const std::string serial = line.substr(0, tab);
                const std::string state = line.substr(tab + 1);
                if (state == "device") online.insert(serial);
                if (state == "unauthorized") unauthorized.insert(serial);
            }
            for (const auto& serial : unauthorized)
                if (warned_.insert(serial).second)
                    DM_LOGW("ADB: %s is unauthorized - accept the USB debugging prompt on the device", serial.c_str());
            const bool install = auto_install_;
            if (check_again_.exchange(false))
                for (auto& [serial, d] : setup_) d.check_app = install, d.tries = 0, d.next_try = {};
            for (const auto& serial : online) set_up(adb, serial, setup_[serial]);
            // Forget unplugged devices so re-plugging sets them up again.
            std::erase_if(setup_, [&](const auto& d) { return !online.count(d.first); });
            std::erase_if(warned_, [&](const std::string& s) { return !unauthorized.count(s); });
            std::lock_guard lock(state_mu_);
            state_.ready.clear();
            for (const auto& [serial, d] : setup_)
                if (d.ready()) state_.ready.push_back(serial);
            if (!auto_install_) state_.install_error.reset();
            state_.unauthorized.assign(unauthorized.begin(), unauthorized.end());
        }
        for (int i = 0; i < 20 && running_; ++i) Sleep(100);
    }
}

}  // namespace dm
