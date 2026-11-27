// SPDX-License-Identifier: MIT
//
// The printf-style number formats of a slider's `format` (the launcher's settings/format.rs): `%g` (the shortest text
// that reads back as the same number), `%d` (rounded to an integer) and `%.Nf` (N <= 10 decimals).
#pragma once

#include <optional>
#include <string>

namespace torecomp::overlay {

struct NumberFormat {
    enum class Kind { General, Integer, Fixed } kind = Kind::General;
    int decimals = 0;  // Fixed
};

// nullopt when `format` is none of the three.
std::optional<NumberFormat> parse_number_format(const std::string& format);

// The text written in the file: "1", "0.25", "3", "0.70".
std::string render_number(const NumberFormat& format, double value);

}  // namespace torecomp::overlay
