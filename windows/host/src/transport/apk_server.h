// Hands the bundled Android app to phones over plain HTTP on the engine's own port, so a
// device without a cable (or USB debugging) can install it: the DisplayMaster app shows a
// QR code for http://<pc>:<port>/DisplayMaster-<version>.apk. Only reachable when Wi-Fi is enabled.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace dm {

class Connection;

// android\DisplayMaster.apk next to the engine (installed builds).
std::filesystem::path bundled_apk_path();

// Where phones download it: /DisplayMaster-<version>.apk. The version is in the link because some
// browsers name the file after the link and ignore the name the PC sends (Content-Disposition):
// without a new name per version, Chrome asks "Download file again?" on every update.
std::string apk_url_path();

// The link of apps and QR codes up to 0.7.1.
constexpr const char* kLegacyApkUrlPath = "/DisplayMaster.apk";

enum class ApkRequest {
    Current,   // apk_url_path(): the app itself
    Moved,     // the old link, or an earlier version's (an app may still hold one): sent on to the current one
    Unknown,
};
ApkRequest classify_apk_request(const std::string& path);

// The bundled app's version: packages hold engine and app of the same version. Empty: none bundled.
std::string bundled_app_version();

// The protocol starts with a binary header; a browser starts with "GET ".
bool looks_like_http(const uint8_t* data, size_t n);

// Answers one HTTP request (`data` holds its start) and closes the connection.
void serve_http(Connection& conn, const uint8_t* data, size_t n);

}  // namespace dm
