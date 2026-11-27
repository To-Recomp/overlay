// SPDX-License-Identifier: MIT
//
// The little a test needs: CHECK, a temporary folder, file helpers and manifest helpers. No framework.
#pragma once

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "torecomp/overlay/instance.h"
#include "torecomp/overlay/model.h"

namespace tests {

inline int g_failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++tests::g_failures;                                                          \
        }                                                                                 \
    } while (0)

// For a string compared with a long expected text: shows both when they differ.
#define CHECK_TEXT(actual, expected)                                                                               \
    do {                                                                                                           \
        const std::string a_ = (actual), e_ = (expected);                                                          \
        if (a_ != e_) {                                                                                            \
            std::fprintf(stderr, "%s:%d: CHECK_TEXT failed: %s\n--- got ---\n%s\n--- expected ---\n%s\n", __FILE__, \
                         __LINE__, #actual, a_.c_str(), e_.c_str());                                               \
            ++tests::g_failures;                                                                                   \
        }                                                                                                          \
    } while (0)

namespace fs = std::filesystem;

inline std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

inline void spit(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

inline bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// A fresh empty folder under the temp directory, removed at the end of the scope.
struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() / ("torecomp-overlay-test-" + std::to_string(++n) + "-" +
                                            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

// Parses a manifest that must be valid.
inline torecomp::overlay::Manifest parse_ok(const std::string& json) {
    torecomp::overlay::Manifest m;
    std::string error;
    if (!torecomp::overlay::Manifest::parse(json, m, error)) {
        std::fprintf(stderr, "unexpected parse error: %s\n", error.c_str());
        ++g_failures;
    }
    return m;
}

// Parses a manifest that must be refused; returns the message.
inline std::string parse_error(const std::string& json) {
    torecomp::overlay::Manifest m;
    std::string error;
    if (torecomp::overlay::Manifest::parse(json, m, error)) {
        std::fprintf(stderr, "manifest should have been refused: %s\n", json.c_str());
        ++g_failures;
    }
    return error;
}

inline const torecomp::overlay::Setting& find_setting(const torecomp::overlay::Manifest& m, const std::string& id) {
    for (const auto& s : m.settings) {
        if (s.id == id) return s;
    }
    std::fprintf(stderr, "no setting `%s`\n", id.c_str());
    ++g_failures;
    static const torecomp::overlay::Setting none;
    return none;
}

void run_toml_tests();
void run_manifest_tests();
void run_instance_tests();
void run_shipped_tests();

}  // namespace tests
