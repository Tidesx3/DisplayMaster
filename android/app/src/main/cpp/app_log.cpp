#include "app_log.h"

#include <android/log.h>
#include <sys/time.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>

namespace dm {
namespace {
constexpr size_t kKeepLines = 60;
std::mutex g_mu;
std::deque<std::string> g_lines;
}  // namespace

void app_log(int priority, const char* tag, const char* fmt, ...) {
    char text[400];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    __android_log_write(priority, tag, text);

    timeval now{};
    gettimeofday(&now, nullptr);
    tm local{};
    localtime_r(&now.tv_sec, &local);
    char time[16];
    snprintf(time, sizeof time, "%02d:%02d:%02d.%03d", local.tm_hour % 24, local.tm_min % 60, local.tm_sec % 61,
             static_cast<int>(now.tv_usec / 1000) % 1000);
    std::lock_guard lock(g_mu);
    g_lines.push_back(std::string(time) + " " + text);
    if (g_lines.size() > kKeepLines) g_lines.pop_front();
}

std::string recent_app_log() {
    std::lock_guard lock(g_mu);
    std::string all;
    for (const auto& line : g_lines) all += line + "\n";
    return all;
}

std::string media_error(long code) {
    const char* words = nullptr;
    switch (code) {
        case 1100: words = "too many video decoders in use on the device"; break;  // INSUFFICIENT_RESOURCE
        case 1101: words = "Android took the decoder away for another app"; break;  // RECLAIMED
        case -10000: words = "unknown error in the device's decoder"; break;
        case -10001: words = "damaged video data"; break;
        case -10002: words = "the device's decoder doesn't support this size or format"; break;
        case -10003: words = "the decoder was already closed"; break;
        case -10004: words = "invalid parameter"; break;
        case -10005: words = "the decoder is in the wrong state"; break;
        default: break;
    }
    return std::to_string(code) + (words ? std::string(", ") + words : "");
}

}  // namespace dm
