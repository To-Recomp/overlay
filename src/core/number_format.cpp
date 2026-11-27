// SPDX-License-Identifier: MIT
#include "number_format.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace torecomp::overlay {

std::optional<NumberFormat> parse_number_format(const std::string& format) {
    if (format == "%g") return NumberFormat{NumberFormat::Kind::General, 0};
    if (format == "%d") return NumberFormat{NumberFormat::Kind::Integer, 0};
    if (format.size() > 3 && format.compare(0, 2, "%.") == 0 && format.back() == 'f') {
        const std::string digits = format.substr(2, format.size() - 3);
        if (digits.size() > 2) return std::nullopt;
        int n = 0;
        for (const char c : digits) {
            if (c < '0' || c > '9') return std::nullopt;
            n = n * 10 + (c - '0');
        }
        if (n <= 10) return NumberFormat{NumberFormat::Kind::Fixed, n};
    }
    return std::nullopt;
}

std::string render_number(const NumberFormat& format, double value) {
    char buf[64];
    switch (format.kind) {
        case NumberFormat::Kind::Integer:
            std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(std::llround(value)));
            return buf;
        case NumberFormat::Kind::Fixed:
            std::snprintf(buf, sizeof buf, "%.*f", format.decimals, value);
            return buf;
        case NumberFormat::Kind::General:
            break;
    }
    for (int digits = 1; digits <= 17; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, value);
        if (std::strtod(buf, nullptr) == value) break;
    }
    return buf;
}

}  // namespace torecomp::overlay
