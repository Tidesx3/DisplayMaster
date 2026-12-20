// Versions as text: "0.7.10" is newer than "0.7.9", and a test build like "0.7.2-test1" comes between
// 0.7.1 and the 0.7.2 it leads up to (docs/development.md, Version numbers).
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace dm {

constexpr int kRelease = 100;  // in place of a test build's number, so a release is newer than all of them

// "0.7.10" -> {0, 7, 10, kRelease}, "0.7.10-test3" -> {0, 7, 10, 3}. Text that isn't a version counts as 0.0.0.
inline std::array<int, 4> parse_version(std::string_view s) {
    const auto number = [](std::string_view digits) {
        int n = 0;
        for (const char c : digits) {
            if (c < '0' || c > '9') break;
            n = std::min(n * 10 + (c - '0'), 1'000'000);
        }
        return n;
    };
    std::array<int, 4> parts{0, 0, 0, kRelease};
    constexpr std::string_view kTest = "-test";
    if (const auto at = s.find(kTest); at != std::string_view::npos) {
        parts[3] = std::min(number(s.substr(at + kTest.size())), kRelease - 1);
        s = s.substr(0, at);
    }
    for (size_t i = 0; i < 3; ++i) {
        parts[i] = number(s);
        const auto dot = s.find('.');
        if (dot == std::string_view::npos) break;
        s = s.substr(dot + 1);
    }
    return parts;
}

// Below 0: `a` is older than `b`, 0: the same, above 0: newer.
inline int compare_versions(std::string_view a, std::string_view b) {
    const auto x = parse_version(a), y = parse_version(b);
    return x < y ? -1 : y < x ? 1 : 0;
}

// The build number of a version's Android app, which is what Android goes by when it installs one
// over another (versionCode in android/app/build.gradle.kts): "0.7.1" -> 70100, "0.7.2-test1" -> 70101,
// "0.7.2" -> 70200. Apps before 0.7.1 have numbers like 700.
inline int64_t app_build(std::string_view version) {
    const auto v = parse_version(version);
    return v[0] * int64_t{1'000'000} + v[1] * 10'000 + v[2] * 100 + v[3] - kRelease;
}

}  // namespace dm
