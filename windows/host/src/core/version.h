// Release versions as text: "0.7.10" is newer than "0.7.9".
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace dm {

// "0.7.10" -> {0, 7, 10}. Text that isn't a version counts as 0.0.0.
inline std::array<int, 3> parse_version(std::string_view s) {
    std::array<int, 3> parts{};
    size_t i = 0;
    for (const char c : s) {
        if (c == '.') {
            if (++i == parts.size()) break;
        } else if (c >= '0' && c <= '9') {
            parts[i] = std::min(parts[i] * 10 + (c - '0'), 1'000'000);
        } else {
            break;
        }
    }
    return parts;
}

// Below 0: `a` is older than `b`, 0: the same, above 0: newer.
inline int compare_versions(std::string_view a, std::string_view b) {
    const auto x = parse_version(a), y = parse_version(b);
    return x < y ? -1 : y < x ? 1 : 0;
}

// The build number of a release's Android app, which is what Android goes by when it installs one
// over another (versionCode in android/app/build.gradle.kts): "0.7.1" -> 70100. Apps before 0.7.1
// have numbers like 700.
inline int64_t app_build(std::string_view version) {
    const auto v = parse_version(version);
    return v[0] * int64_t{1'000'000} + v[1] * 10'000 + v[2] * 100;
}

}  // namespace dm
