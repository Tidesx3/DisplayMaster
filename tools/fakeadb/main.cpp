// Stands in for adb.exe in tools\integration_test.ps1: plays one USB device from text files in
// %DM_FAKEADB%, so installing the app over USB can be tested without a device.
//   boot.txt     what `getprop sys.boot_completed` answers
//   version.txt  the installed app's version (missing: not installed)
//   build.txt    its build number (missing: 1)
//   install.txt  one answer per install, e.g. "Failure [INSTALL_FAILED_USER_RESTRICTED]"; none left: it works
//   becomes.txt  the app's version after an install that worked
//   calls.log    every command the engine ran
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path dir;

std::vector<std::string> lines(const char* name) {
    std::ifstream f(dir / name);
    std::vector<std::string> all;
    for (std::string l; std::getline(f, l);)
        if (!l.empty()) all.push_back(l);
    return all;
}

std::string first(const char* name) {
    const auto all = lines(name);
    return all.empty() ? "" : all.front();
}

}  // namespace

int main(int argc, char** argv) {
    const char* where = std::getenv("DM_FAKEADB");
    if (!where) return 1;
    dir = where;
    std::string cmd;
    for (int i = 1; i < argc; ++i) cmd += (i > 1 ? " " : "") + std::string(argv[i]);
    std::ofstream(dir / "calls.log", std::ios::app) << cmd << "\n";
    const auto is = [&](const char* text) { return cmd.find(text) != std::string::npos; };

    if (cmd == "devices") {
        printf("List of devices attached\nFAKE0001\tdevice\n\n");
    } else if (is("sys.boot_completed")) {
        printf("%s\n", first("boot.txt").c_str());
    } else if (is("device_name")) {
        printf("Test phone\n");
    } else if (is("dumpsys package")) {
        if (const auto v = first("version.txt"); !v.empty()) {
            const auto build = first("build.txt");
            printf("    versionCode=%s minSdk=24 targetSdk=36\n    versionName=%s\n",
                   build.empty() ? "1" : build.c_str(), v.c_str());
        }
    } else if (is(" install ")) {
        printf("Performing Streamed Install\n");
        auto answers = lines("install.txt");
        if (!answers.empty()) {
            printf("adb: failed to install %s: %s\n", argv[argc - 1], answers.front().c_str());
            std::ofstream rest(dir / "install.txt", std::ios::trunc);
            for (size_t i = 1; i < answers.size(); ++i) rest << answers[i] << "\n";
            return 1;
        }
        std::ofstream(dir / "version.txt", std::ios::trunc) << first("becomes.txt") << "\n";
        printf("Success\n");
    }
    return 0;
}
