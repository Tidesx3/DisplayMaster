#include "transport/adb.h"
#include "transport/apk_server.h"

#include <windows.h>

#include <chrono>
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

// Device without the app, or with another version than this engine's: install the APK
// bundled next to the engine (android\DisplayMaster.apk), so the cable is all that's needed
// and PC updates reach the device too.
void AdbManager::ensure_app_installed(const std::wstring& adb, const std::wstring& serial) {
    std::string out;
    run(adb + L" -s " + serial + L" shell dumpsys package " + to_wide(kAppPackage), out);
    constexpr std::string_view kKey = "versionName=";
    const auto at = out.find(kKey);
    const auto begin = at + kKey.size();
    const std::string installed =
        at == std::string::npos ? "" : out.substr(begin, out.find_first_of("\r\n ", begin) - begin);
    if (installed == DM_VERSION) return;
    if (compare_versions(installed, DM_VERSION) > 0) {
        // Updated by a newer PC, or by itself over Wi-Fi. Android refuses to go back anyway.
        DM_LOGI("ADB: the DisplayMaster app on %s is newer (%s) than this PC's (%s) - keeping it",
                to_utf8(serial).c_str(), installed.c_str(), DM_VERSION);
        return;
    }

    const fs::path apk = bundled_apk_path();
    std::error_code ec;
    if (!fs::exists(apk, ec)) {
        DM_LOGW("ADB: %s doesn't have the DisplayMaster app and no APK is bundled", to_utf8(serial).c_str());
        return;
    }
    if (installed.empty())
        DM_LOGI("ADB: installing the DisplayMaster app on %s", to_utf8(serial).c_str());
    else
        DM_LOGI("ADB: updating the DisplayMaster app on %s (%s -> %s)", to_utf8(serial).c_str(), installed.c_str(),
                DM_VERSION);
    if (run(adb + L" -s " + serial + L" install -r \"" + apk.wstring() + L"\"", out, 120000) == 0) return;
    if (out.find("INSTALL_FAILED_UPDATE_INCOMPATIBLE") != std::string::npos)
        // Releases are signed so installed apps always update (docs/android-signing.md); this
        // means a copy signed by someone else, e.g. built from source.
        DM_LOGW("ADB: can't update the DisplayMaster app on %s: it was signed with another key (a self-built "
                "copy?). Uninstall it on the device once, then reconnect.",
                to_utf8(serial).c_str());
    else
        DM_LOGW("ADB: install failed: %s", out.c_str());
}

AdbManager::DeviceState AdbManager::devices() const {
    std::lock_guard lock(state_mu_);
    return state_;
}

void AdbManager::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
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
            for (const auto& serial : online) {
                if (configured_.count(serial)) continue;
                const std::wstring s = to_wide(serial);
                const std::wstring p = std::to_wstring(port_);
                std::string o;
                if (run(adb + L" -s " + s + L" reverse tcp:" + p + L" tcp:" + p, o) != 0) {
                    DM_LOGW("ADB: reverse failed for %s: %s", serial.c_str(), o.c_str());
                    continue;
                }
                DM_LOGI("ADB: %s ready (reverse tcp:%u)", serial.c_str(), port_);
                if (auto_install_) ensure_app_installed(adb, s);
                else DM_LOGI("ADB: skipping the app check on %s (auto-install is off)", serial.c_str());
                if (auto_launch_)
                    run(adb + L" -s " + s + L" shell am start -n " + to_wide(kAppComponent) +
                            L" --ez com.displaymaster.extra.USB_CONNECT true",
                        o);
                configured_.insert(serial);
            }
            // Forget unplugged devices so re-plugging sets them up again.
            std::erase_if(configured_, [&](const std::string& s) { return !online.count(s); });
            std::erase_if(warned_, [&](const std::string& s) { return !unauthorized.count(s); });
            std::lock_guard lock(state_mu_);
            state_.ready.assign(configured_.begin(), configured_.end());
            state_.unauthorized.assign(unauthorized.begin(), unauthorized.end());
        }
        for (int i = 0; i < 20 && running_; ++i) Sleep(100);
    }
}

}  // namespace dm
