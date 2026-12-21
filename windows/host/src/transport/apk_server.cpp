#include "transport/apk_server.h"

#include <windows.h>

#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "core/log.h"
#include "transport/connection.h"

namespace dm {
namespace fs = std::filesystem;

namespace {

bool send_text(Connection& conn, const std::string& s) {
    return conn.send(std::vector<uint8_t>(s.begin(), s.end()));
}

void respond(Connection& conn, const char* status, const std::string& body) {
    send_text(conn, std::string("HTTP/1.1 ") + status +
                        "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
                        std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
}

}  // namespace

fs::path bundled_apk_path() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return fs::path(exe).parent_path() / L"android" / L"DisplayMaster.apk";
}

std::string bundled_app_version() {
    std::error_code ec;
    return fs::exists(bundled_apk_path(), ec) ? DM_VERSION : "";
}

std::string apk_url_path() { return "/DisplayMaster-" DM_VERSION ".apk"; }

ApkRequest classify_apk_request(const std::string& path) {
    if (path == apk_url_path()) return ApkRequest::Current;
    const std::string prefix = "/DisplayMaster-", suffix = ".apk";
    const bool versioned = path.size() > prefix.size() + suffix.size() && path.rfind(prefix, 0) == 0 &&
                           path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0;
    return path == kLegacyApkUrlPath || versioned ? ApkRequest::Moved : ApkRequest::Unknown;
}

bool looks_like_http(const uint8_t* data, size_t n) {
    return (n >= 4 && std::memcmp(data, "GET ", 4) == 0) || (n >= 5 && std::memcmp(data, "HEAD ", 5) == 0);
}

void serve_http(Connection& conn, const uint8_t* data, size_t n) {
    // Request line: METHOD SP PATH SP VERSION. Nothing else of the request matters.
    const std::string head(reinterpret_cast<const char*>(data), n);
    const bool is_head = head.rfind("HEAD ", 0) == 0;
    const size_t start = head.find(' ') + 1;
    const size_t end = head.find(' ', start);
    const std::string path = end == std::string::npos ? "" : head.substr(start, end - start);

    const ApkRequest request = classify_apk_request(path);
    if (request == ApkRequest::Unknown) {
        respond(conn, "404 Not Found", "DisplayMaster: scan the QR code in the DisplayMaster app on the PC.\n");
        conn.close_gracefully();
        return;
    }
    const fs::path apk = bundled_apk_path();
    std::ifstream f(apk, std::ios::binary);
    std::error_code ec;
    const auto size = fs::file_size(apk, ec);
    if (!f || ec) {
        respond(conn, "404 Not Found", "The Android app isn't bundled with this installation.\n");
        conn.close_gracefully();
        return;
    }
    if (request == ApkRequest::Moved) {
        // Browsers follow a relative Location, and so does the update check of apps up to 0.7.1
        // (HttpURLConnection, HEAD). The browser then names the file after the new link.
        DM_LOGI("An older app link from %s: sent on to %s", conn.peer().c_str(), apk_url_path().c_str());
        send_text(conn, "HTTP/1.1 302 Found\r\nLocation: " + apk_url_path() +
                            "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        conn.close_gracefully();
        return;
    }
    DM_LOGI("Sending the Android app %s to %s", DM_VERSION, conn.peer().c_str());
    send_text(conn, "HTTP/1.1 200 OK\r\nContent-Type: application/vnd.android.package-archive\r\n"
                    "Content-Disposition: attachment; filename=\"DisplayMaster-" DM_VERSION ".apk\"\r\n"  // a new name per version, or Chrome asks "Download file again?"
                    "Content-Length: " + std::to_string(size) + "\r\nConnection: close\r\n\r\n");
    if (!is_head) {
        uint64_t sent = 0;
        std::vector<uint8_t> buf(256 * 1024);
        while (f) {
            f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            const auto got = static_cast<size_t>(f.gcount());
            if (!got) break;
            buf.resize(got);
            if (!conn.send(buf)) break;
            sent += got;
            buf.resize(256 * 1024);
        }
        if (sent == size)
            DM_LOGI("The Android app was sent to %s completely", conn.peer().c_str());
        else
            DM_LOGW("Sending the Android app to %s stopped after %llu of %llu bytes", conn.peer().c_str(),
                    static_cast<unsigned long long>(sent), static_cast<unsigned long long>(size));
    }
    conn.close_gracefully();
}

}  // namespace dm
