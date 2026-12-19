// USB via ADB: for every authorized device, set up `adb reverse` so the app can
// reach the host at 127.0.0.1:<port>, and (optionally) launch the app so plugging
// in the cable is all the user has to do.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace dm {

// What a failed `adb install` means. `code` (the PC app has a text for each): "blocked", "no_answer",
// "other_key", "storage", "old_android" or "failed". `retry`: it may work a moment later.
struct InstallProblem {
    const char* code;
    bool retry;
};
InstallProblem classify_install_failure(int exit_code, const std::string& output);
// The line of adb's output that says why, without the serial number and this PC's paths: it ends
// up in public bug reports.
std::string install_failure_detail(const std::string& output, const std::string& serial);

class AdbManager {
public:
    // The app couldn't be installed or updated. Kept until it worked on that device, so the user
    // can unplug it meanwhile.
    struct InstallError {
        int id = 0;
        std::string serial;
        std::string device;  // the name the user gave it, or the model
        std::string code;
        std::string detail;  // English, technical
    };
    ~AdbManager() { stop(); }
    bool start(uint16_t port, bool auto_launch_app, bool auto_install_app);
    void stop();
    const std::wstring& adb_path() const { return adb_; }

    struct DeviceState {
        std::vector<std::string> ready;         // adb reverse set up
        std::vector<std::string> unauthorized;  // waiting for the USB debugging prompt
        std::optional<InstallError> install_error;
    };
    DeviceState devices() const;

    static std::wstring find_adb();
    // Runs a command line, returns exit code; stdout+stderr in `output`.
    static int run(const std::wstring& cmdline, std::string& output, uint32_t timeout_ms = 10000);

    // Live change of the auto-install behaviour. Switched on, devices that are already plugged in
    // get the app too.
    void set_auto_install(bool on) {
        if (!auto_install_.exchange(on) && on) check_again_ = true;
    }

private:
    enum class Install { NotNeeded, Done, Failed, Retry };
    // A plugged-in device on its way to a running app.
    struct Setup {
        int boot_polls = 0;
        bool reversed = false;   // adb reverse is set up
        bool check_app = false;  // the app still has to be checked (and installed)
        bool launch = false;     // ... and then started
        int tries = 0;
        std::chrono::steady_clock::time_point next_try{};
        bool ready() const { return reversed && !check_app; }
    };
    void loop();
    void set_up(const std::wstring& adb, const std::string& serial, Setup& d);
    Install ensure_app_installed(const std::wstring& adb, const std::string& serial, bool last_try);
    std::string device_name(const std::wstring& adb, const std::wstring& serial);

    std::wstring adb_;
    uint16_t port_ = 0;
    bool auto_launch_ = true;
    std::atomic<bool> auto_install_{true};  // set from the control pipe while the loop runs
    std::atomic<bool> check_again_{false};
    std::map<std::string, Setup> setup_;  // by serial
    std::set<std::string> warned_;      // unauthorized serials already reported
    std::thread thread_;
    std::atomic<bool> running_{false};
    mutable std::mutex state_mu_;
    DeviceState state_;
    int install_error_seq_ = 0;
};

}  // namespace dm
