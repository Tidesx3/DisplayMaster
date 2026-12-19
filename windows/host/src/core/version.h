// Release versions as text: "0.7.10" is newer than "0.7.9".
#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace dm {

// Below 0: `a` is older than `b`, 0: the same, above 0: newer. Text that isn't a version counts as 0.0.0.
inline int compare_versions(std::string_view a, std::string_view b) {
    auto parse = [](std::string_view s) {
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
    };
    const auto x = parse(a), y = parse(b);
    return x < y ? -1 : y < x ? 1 : 0;
}

}  // namespace dm
