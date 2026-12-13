// SPDX-License-Identifier: MIT
//
// A manifest resolved against an instance's configuration files: the current value of every setting, and writing one
// change. Files are edited in place (comments, order and unknown keys are kept); a write is atomic. The same rules as
// the launcher's settings module (launcher/src-tauri/src/settings): a choice is the one whose `set` values all match
// the file (or the `defaults`), a key missing from the file falls back to `defaults`, a rejected change is not written.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "torecomp/overlay/model.h"

namespace torecomp::overlay {

struct Paths {
    std::string data, install, home, documents, local, config;  // the placeholders of the manifest's paths
};

struct Value {
    int choice = -1;                 // Choices: index of the matching choice, -1 when none matches; Dynamic: -1
    std::string dynamic;             // Dynamic: the item written in the file ("" = default)
    double number = 0;               // Slider
    std::vector<std::string> keys;   // Bindings: one list per action, see Instance::keys()
    std::string text;                // Text
    bool known = false;              // false when neither the file nor `defaults` give a value
};

class Instance {
public:
    Instance(Manifest manifest, Paths paths);
    ~Instance();

    const Manifest& manifest() const;

    Value read(const Setting& s) const;
    // The names of one binding action (a Bindings setting has several), in the launcher's spelling.
    std::vector<std::string> keys(const Setting& s, const BindingAction& action) const;
    // False when `when` does not hold: the setting is shown greyed out and refuses changes.
    bool enabled(const Setting& s) const;
    // The raw TOML text of "table/key" in a config ("main" or "input"...), or nullopt.
    std::optional<std::string> raw(const std::string& config, const std::string& key) const;

    // Each returns false with `error` when the change is refused (out of range, unknown key name, too many keys,
    // setting disabled, file not writable); nothing is written then.
    bool select(const Setting& s, int choice, std::string& error);
    bool select_dynamic(const Setting& s, const std::string& item, std::string& error);
    bool set_number(const Setting& s, double value, std::string& error);
    bool set_keys(const Setting& s, const BindingAction& action, const std::vector<std::string>& names, std::string& error);
    bool set_text(const Setting& s, const std::string& value, std::string& error);
    // Writes one key of a config no setting describes (state a Host row keeps: the cheats that are on, a play time...):
    // `toml_value` is the TOML text of the value (`"\"a|b\""`, `true`, `3`). Same rules as the other writes: the file is
    // re-read first, edited in place and replaced atomically; refused when the config is not declared or unwritable.
    bool set_raw(const std::string& config, const std::string& key, const std::string& toml_value, std::string& error);

    // Re-reads the files (the launcher may have changed them); true when a value changed.
    bool reload();
    // Incremented by every change, ours or found by reload().
    uint64_t generation() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace torecomp::overlay
