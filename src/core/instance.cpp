// SPDX-License-Identifier: MIT
//
// A manifest resolved against the configuration files: a port of the launcher's settings module (mod.rs, store.rs,
// paths.rs). TOML is read and edited in place by TomlDoc, JSON by nlohmann; a key is "table/key" (nested by `/`, a key
// without `/` is top level). Every write reloads the file, changes only the asked keys and replaces the file
// atomically, so a change made meanwhile by the launcher is kept.
#include "torecomp/overlay/instance.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>

#include <nlohmann/json.hpp>

#include "number_format.h"
#include "toml_edit.h"

namespace torecomp::overlay {

namespace {

namespace fs = std::filesystem;
using ordered_json = nlohmann::ordered_json;

constexpr size_t kMaxTextLength = 256;

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

// A value as compared: strings decoded (`"fit"`, `'fit'` and `fit` agree).
std::string normalised(const std::string& text) {
    const std::string t = trim(text);
    std::string decoded;
    return TomlDoc::unquote(t, decoded) ? decoded : t;
}

bool as_number(const std::string& text, double& out) {
    if (text.empty()) return false;
    char* end = nullptr;
    out = std::strtod(text.c_str(), &end);
    return *end == '\0' && std::isfinite(out);
}

// `1` and `1.0` are the same value; everything else is compared as text.
bool same_value(const std::string& a, const std::string& b) {
    const std::string x = normalised(a), y = normalised(b);
    if (x == y) return true;
    double dx, dy;
    return as_number(x, dx) && as_number(y, dy) && dx == dy;
}

size_t utf8_length(const std::string& s) {
    size_t n = 0;
    for (const unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

bool has_control_character(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; });
}

std::vector<std::string> split(const std::string& text, const std::string& separator) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t at = text.find(separator, start);
        const std::string part = trim(text.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (!part.empty()) out.push_back(part);
        if (at == std::string::npos) break;
        start = at + separator.size();
    }
    return out;
}

bool plain_key(const std::string& key) {
    return !key.empty() && std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

std::vector<std::string> path_parts(const std::string& key) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t at = key.find('/', start);
        parts.push_back(key.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) break;
        start = at + 1;
    }
    return parts;
}

// "a/b/key" -> table "a.b", key "key" (parts that need it are quoted, as a TOML header must).
bool split_toml_key(const std::string& path, std::string& table, std::string& key) {
    std::vector<std::string> parts = path_parts(path);
    if (std::any_of(parts.begin(), parts.end(), [](const std::string& p) { return p.empty(); })) return false;
    key = parts.back();
    parts.pop_back();
    table.clear();
    for (const std::string& p : parts) table += (table.empty() ? "" : ".") + (plain_key(p) ? p : TomlDoc::quote(p));
    return true;
}

bool valid_toml_value(const std::string& raw) {
    const std::string t = trim(raw);
    if (t.empty() || t.find('\n') != std::string::npos) return false;
    std::string decoded;
    double number;
    return t == "true" || t == "false" || TomlDoc::unquote(t, decoded) || as_number(t, number) || t.front() == '[' || t.front() == '{';
}

// The placeholders of a manifest path ({data}, {install}...) filled in; false with `error` when one has no value.
bool expand(const std::string& text, const Paths& paths, std::string& out, std::string& error) {
    const std::pair<const char*, const std::string*> known[] = {
        {"{data}", &paths.data},         {"{install}", &paths.install}, {"{home}", &paths.home},
        {"{documents}", &paths.documents}, {"{local}", &paths.local},     {"{config}", &paths.config},
    };
    out = text;
    for (const auto& [placeholder, value] : known) {
        const std::string name = placeholder;
        size_t at = out.find(name);
        if (at == std::string::npos) continue;
        if (value->empty()) {
            error = name + " isn't available on this system";
            return false;
        }
        for (; at != std::string::npos; at = out.find(name, at + value->size())) out.replace(at, name.size(), *value);
    }
    if (const size_t open = out.find('{'); open != std::string::npos) {
        const size_t close = out.find('}', open);
        error = "`" + out.substr(open, close == std::string::npos ? std::string::npos : close - open + 1) +
                "` can't be used in a settings file path";
        return false;
    }
    return true;
}

// One configuration file, loaded: a TOML document or a JSON tree, or the reason it could not be.
struct File {
    std::string path;
    bool json = false;
    std::string error;  // non-empty: the file is unavailable (reads give the defaults, writes are refused)
    TomlDoc toml;
    ordered_json tree = ordered_json::object();

    static File load(const ConfigFile& config, const Paths& paths) {
        File f;
        f.json = config.format == "json";

        std::string first_error;
        std::string chosen;
        std::string fallback;
        for (const std::string& candidate : config.paths) {
            std::string resolved, error;
            if (!expand(candidate, paths, resolved, error)) {
                if (first_error.empty()) first_error = "config `" + config.id + "`: " + error;
                continue;
            }
            if (fallback.empty()) fallback = resolved;
            std::error_code ec;
            const fs::path folder = fs::path(resolved).parent_path();
            if (folder.empty() || fs::is_directory(folder, ec)) {
                chosen = resolved;
                break;
            }
        }
        f.path = chosen.empty() ? fallback : chosen;
        if (f.path.empty()) {
            f.error = first_error;
            return f;
        }

        std::string text;
        std::error_code ec;
        if (!read_text_file(f.path, text)) {
            if (fs::exists(f.path, ec)) f.error = "Can't read " + f.path;
            return f;  // a missing file is an empty one
        }
        if (!f.json) {
            f.toml = TomlDoc(text);
        } else if (!trim(text).empty()) {
            ordered_json parsed = ordered_json::parse(text, nullptr, false);
            if (parsed.is_discarded()) f.error = f.path + " isn't valid JSON";
            else if (!parsed.is_object()) f.error = f.path + " isn't a JSON object";
            else f.tree = std::move(parsed);
        }
        return f;
    }

    const ordered_json* json_at(const std::string& key) const {
        const ordered_json* node = &tree;
        for (const std::string& part : path_parts(key)) {
            if (!node->is_object()) return nullptr;
            const auto it = node->find(part);
            if (it == node->end()) return nullptr;
            node = &*it;
        }
        return node;
    }

    // The value as the file spells it (`"xenos"`, `1`, `true`), or nullopt.
    std::optional<std::string> raw(const std::string& key) const {
        if (json) {
            const ordered_json* node = json_at(key);
            return node ? std::optional<std::string>(node->dump()) : std::nullopt;
        }
        std::string table, leaf;
        if (!split_toml_key(key, table, leaf)) return std::nullopt;
        return toml.raw(table, leaf);
    }

    // Like raw() but a string comes back decoded.
    std::optional<std::string> string(const std::string& key) const {
        if (json) {
            const ordered_json* node = json_at(key);
            if (!node) return std::nullopt;
            return node->is_string() ? node->get<std::string>() : node->dump();
        }
        const auto r = raw(key);
        std::string decoded;
        if (r && TomlDoc::unquote(*r, decoded)) return decoded;
        return r;
    }

    // A list of names: an array of strings, or one string split by `separator`; nullopt when absent or not either.
    std::optional<std::vector<std::string>> names(const std::string& key, const std::string& separator) const {
        if (json) {
            const ordered_json* node = json_at(key);
            if (!node) return std::nullopt;
            if (node->is_string()) return split(node->get<std::string>(), separator);
            if (!node->is_array()) return std::nullopt;
            std::vector<std::string> out;
            for (const auto& item : *node) {
                if (!item.is_string()) return std::nullopt;
                out.push_back(item.get<std::string>());
            }
            return out;
        }
        std::string table, leaf;
        if (!split_toml_key(key, table, leaf)) return std::nullopt;
        return toml.get_names(table, leaf, separator);
    }

    // `raw` is TOML text (or JSON text, for a JSON file; text that is not JSON is stored as a string).
    bool set_raw(const std::string& key, const std::string& raw, std::string& err) {
        if (!json) {
            if (!valid_toml_value(raw)) {
                err = "`" + raw + "` isn't a valid TOML value for `" + key + "`";
                return false;
            }
            std::string table, leaf;
            if (!split_toml_key(key, table, leaf)) {
                err = "`" + key + "` isn't a valid key";
                return false;
            }
            toml.set_raw(table, leaf, trim(raw));
            return true;
        }
        ordered_json value = ordered_json::parse(raw, nullptr, false);
        if (value.is_discarded()) value = raw;
        return set_json(key, std::move(value), err);
    }

    bool set_string(const std::string& key, const std::string& text, std::string& err) {
        if (json) return set_json(key, ordered_json(text), err);
        return set_raw(key, TomlDoc::quote(text), err);
    }

    bool set_json(const std::string& key, ordered_json value, std::string& err) {
        const std::vector<std::string> parts = path_parts(key);
        if (std::any_of(parts.begin(), parts.end(), [](const std::string& p) { return p.empty(); })) {
            err = "`" + key + "` isn't a valid key";
            return false;
        }
        ordered_json* node = &tree;
        for (size_t i = 0; i + 1 < parts.size(); ++i) {
            ordered_json& child = (*node)[parts[i]];
            if (child.is_null()) child = ordered_json::object();
            if (!child.is_object()) {
                err = "`" + parts[i] + "` in `" + key + "` isn't an object";
                return false;
            }
            node = &child;
        }
        (*node)[parts.back()] = std::move(value);
        return true;
    }

    std::string text() const {
        if (!json) return toml.text();
        return tree.dump(2, ' ', false, ordered_json::error_handler_t::replace) + "\n";
    }
};

}  // namespace

struct Instance::Impl {
    Manifest manifest;
    Paths paths;
    std::map<std::string, File> files;  // by config id
    uint64_t generation = 0;

    // read() and keys() are asked for every row of every frame: kept until a file changes.
    mutable std::map<std::string, Value> values;
    mutable std::map<std::string, std::vector<std::string>> action_keys;

    void load_all() {
        files.clear();
        for (const ConfigFile& config : manifest.configs) files.emplace(config.id, File::load(config, paths));
        values.clear();
        action_keys.clear();
    }

    const ConfigFile* config_of(const std::string& id) const {
        for (const ConfigFile& c : manifest.configs) {
            if (c.id == id) return &c;
        }
        return nullptr;
    }

    // The config a setting's keys live in; an `args` setting's `when` keys are looked up in `main`.
    const File* file_of(const Setting& s) const {
        const auto it = files.find(s.config == "args" ? "main" : s.config);
        return it == files.end() ? nullptr : &it->second;
    }

    // The game's default of `key`: the asking setting's own, else any setting's of the same config (a `when`
    // condition may name a key another setting owns).
    std::optional<std::string> default_of(const std::string& config, const Setting* s, const std::string& key) const {
        if (s) {
            if (const auto it = s->defaults.find(key); it != s->defaults.end()) return it->second;
        }
        for (const Setting& other : manifest.settings) {
            if (other.config != config) continue;
            if (const auto it = other.defaults.find(key); it != other.defaults.end()) return it->second;
        }
        return std::nullopt;
    }

    // The file's value of `key`, else its default.
    std::optional<std::string> raw_value(const Setting& s, const std::string& key) const {
        if (const File* f = file_of(s); f && f->error.empty()) {
            if (auto v = f->raw(key)) return v;
        }
        return default_of(s.config == "args" ? "main" : s.config, &s, key);
    }

    std::optional<std::string> string_value(const Setting& s, const std::string& key) const {
        if (const File* f = file_of(s); f && f->error.empty()) {
            if (auto v = f->string(key)) return v;
        }
        const auto d = default_of(s.config == "args" ? "main" : s.config, &s, key);
        return d ? std::optional<std::string>(normalised(*d)) : std::nullopt;
    }

    bool enabled(const Setting& s) const {
        for (const auto& [key, expected] : s.when) {
            const auto actual = raw_value(s, key);
            if (!actual || !same_value(*actual, expected)) return false;
        }
        return true;
    }

    // File spelling -> the launcher's names (`names` maps the launcher's to the file's).
    std::vector<std::string> display_names(const Bindings& b, std::vector<std::string> names) const {
        for (std::string& n : names) {
            for (const auto& [ours, theirs] : b.names) {
                if (theirs == n) {
                    n = ours;
                    break;
                }
            }
        }
        return names;
    }

    std::optional<std::vector<std::string>> action_names(const Setting& s, const BindingAction& a) const {
        if (const File* f = file_of(s); f && f->error.empty()) {
            if (auto names = f->names(a.key, s.bindings.separator)) return names;
        }
        const auto d = default_of(s.config, &s, a.key);
        if (!d) return std::nullopt;
        return split(normalised(*d), s.bindings.separator);
    }

    Value compute(const Setting& s) const {
        Value v;
        if (s.config == "args") return v;  // remembered by the launcher, not in a file

        if (s.dynamic) {
            if (const auto item = string_value(s, s.dynamic->key)) {
                v.dynamic = *item;
                v.known = true;
            }
            return v;
        }
        switch (s.kind) {
            case ControlKind::Choices:
                for (size_t i = 0; i < s.choices.size() && v.choice < 0; ++i) {
                    bool all = !s.choices[i].set.empty();
                    for (const auto& [key, expected] : s.choices[i].set) {
                        const auto actual = raw_value(s, key);
                        if (!actual || !same_value(*actual, expected)) {
                            all = false;
                            break;
                        }
                    }
                    if (all) v.choice = int(i);
                }
                v.known = v.choice >= 0;
                if (!v.known && !s.choices.empty() && !s.choices[0].set.empty()) {
                    // What the file holds when no choice matches.
                    if (auto custom = string_value(s, s.choices[0].set.begin()->first)) {
                        v.text = *custom;
                        v.known = true;
                    }
                }
                break;
            case ControlKind::Slider:
                v.number = s.slider.min;
                if (const auto text = string_value(s, s.slider.key); text && as_number(trim(*text), v.number)) v.known = true;
                else v.number = s.slider.min;
                break;
            case ControlKind::Text:
                if (const auto text = string_value(s, s.text_key)) {
                    v.text = *text;
                    v.known = true;
                }
                break;
            case ControlKind::Bindings:
                for (const BindingAction& a : s.bindings.actions) {
                    const auto names = action_names(s, a);
                    v.known = v.known || names.has_value();
                    std::string joined;
                    if (names) {
                        for (const std::string& n : display_names(s.bindings, *names)) joined += (joined.empty() ? "" : s.bindings.separator) + n;
                    }
                    v.keys.push_back(std::move(joined));
                }
                break;
        }
        return v;
    }

    bool refuse_unwritable(const Setting& s, std::string& error) const {
        if (s.config == "args") {
            error = s.label + " is set by the launcher; the overlay can't change it.";
            return true;
        }
        if (!enabled(s)) {
            error = s.label + " isn't available with the current settings.";
            return true;
        }
        return false;
    }

    // Reloads the setting's file, lets `edit` change it, writes it atomically; only then does the change become ours.
    template <class Edit>
    bool write(const Setting& s, std::string& error, Edit edit) {
        if (refuse_unwritable(s, error)) return false;
        return write_config(s.config, error, std::move(edit));
    }

    template <class Edit>
    bool write_config(const std::string& config_id, std::string& error, Edit edit) {
        const ConfigFile* config = config_of(config_id);
        if (!config) {
            error = "config `" + config_id + "` isn't declared";
            return false;
        }
        File work = File::load(*config, paths);
        if (!work.error.empty()) {
            error = work.error;
            return false;
        }
        if (!edit(work, error)) return false;
        if (!write_text_file(work.path, work.text(), error)) return false;
        files.insert_or_assign(config_id, std::move(work));
        values.clear();
        action_keys.clear();
        ++generation;
        return true;
    }
};

Instance::Instance(Manifest manifest, Paths paths) : impl_(std::make_unique<Impl>()) {
    impl_->manifest = std::move(manifest);
    impl_->paths = std::move(paths);
    impl_->load_all();
}

Instance::~Instance() = default;

const Manifest& Instance::manifest() const { return impl_->manifest; }

Value Instance::read(const Setting& s) const {
    const auto it = impl_->values.find(s.id);
    if (it != impl_->values.end()) return it->second;
    return impl_->values.emplace(s.id, impl_->compute(s)).first->second;
}

std::vector<std::string> Instance::keys(const Setting& s, const BindingAction& action) const {
    const std::string cache_key = s.id + '\n' + action.key;
    const auto it = impl_->action_keys.find(cache_key);
    if (it != impl_->action_keys.end()) return it->second;
    std::vector<std::string> names;
    if (s.config != "args") {
        if (const auto file_names = impl_->action_names(s, action)) names = impl_->display_names(s.bindings, *file_names);
    }
    return impl_->action_keys.emplace(cache_key, std::move(names)).first->second;
}

bool Instance::enabled(const Setting& s) const { return impl_->enabled(s); }

std::optional<std::string> Instance::raw(const std::string& config, const std::string& key) const {
    const auto it = impl_->files.find(config);
    if (it != impl_->files.end() && it->second.error.empty()) {
        if (auto v = it->second.raw(key)) return v;
    }
    return impl_->default_of(config, nullptr, key);
}

bool Instance::select(const Setting& s, int choice, std::string& error) {
    if (s.kind != ControlKind::Choices || s.dynamic) {
        error = s.label + " has no choices.";
        return false;
    }
    if (choice < 0 || size_t(choice) >= s.choices.size()) {
        error = s.label + ": choice " + std::to_string(choice) + " doesn't exist.";
        return false;
    }
    return impl_->write(s, error, [&](File& f, std::string& err) {
        for (const auto& [key, value] : s.choices[size_t(choice)].set) {
            if (!f.set_raw(key, value, err)) return false;
        }
        return true;
    });
}

bool Instance::select_dynamic(const Setting& s, const std::string& item, std::string& error) {
    if (!s.dynamic) {
        error = s.label + " isn't a list from the program.";
        return false;
    }
    return impl_->write(s, error, [&](File& f, std::string& err) { return f.set_string(s.dynamic->key, item, err); });
}

bool Instance::set_number(const Setting& s, double value, std::string& error) {
    if (s.kind != ControlKind::Slider) {
        error = s.label + " isn't a slider.";
        return false;
    }
    const Slider& sl = s.slider;
    const double slack = (sl.max - sl.min) * 1e-9;
    if (!std::isfinite(value) || value < sl.min - slack || value > sl.max + slack) {
        error = s.label + " must be between " + render_number({}, sl.min) + " and " + render_number({}, sl.max) + ".";
        return false;
    }
    // On the slider's grid, inside its range, without the noise of the arithmetic (0.7000000000000001).
    double v = sl.min + std::round((value - sl.min) / sl.step) * sl.step;
    v = std::clamp(v, sl.min, sl.max);
    char tidy[40];
    std::snprintf(tidy, sizeof tidy, "%.12g", v);
    v = std::strtod(tidy, nullptr);
    const NumberFormat format = parse_number_format(sl.format).value_or(NumberFormat{});
    const std::string text = render_number(format, v);
    return impl_->write(s, error, [&](File& f, std::string& err) { return f.set_raw(sl.key, text, err); });
}

bool Instance::set_keys(const Setting& s, const BindingAction& action, const std::vector<std::string>& names, std::string& error) {
    if (s.kind != ControlKind::Bindings) {
        error = s.label + " has no key bindings.";
        return false;
    }
    const Bindings& b = s.bindings;
    const auto found = std::find_if(b.actions.begin(), b.actions.end(), [&](const BindingAction& a) { return a.key == action.key; });
    if (found == b.actions.end()) {
        error = s.label + ": unknown action `" + action.key + "`.";
        return false;
    }
    if (names.size() > size_t(b.max)) {
        error = "An action takes at most " + std::to_string(b.max) + " keys.";
        return false;
    }
    std::string joined;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string& name = names[i];
        if (trim(name).empty()) {
            error = "A key name can't be empty.";
            return false;
        }
        if (name.find(b.separator) != std::string::npos || has_control_character(name)) {
            error = "`" + name + "` isn't a key this setting accepts.";
            return false;
        }
        if (std::find(names.begin(), names.begin() + std::ptrdiff_t(i), name) != names.begin() + std::ptrdiff_t(i)) {
            error = "`" + name + "` is listed twice.";
            return false;
        }
        const auto theirs = b.names.find(name);
        joined += (i ? b.separator : "") + (theirs == b.names.end() ? name : theirs->second);
    }
    return impl_->write(s, error, [&](File& f, std::string& err) { return f.set_string(found->key, joined, err); });
}

bool Instance::set_raw(const std::string& config, const std::string& key, const std::string& toml_value, std::string& error) {
    if (key.empty() || has_control_character(key) || toml_value.empty() || has_control_character(toml_value)) {
        error = "set_raw needs a key and a one-line TOML value.";
        return false;
    }
    return impl_->write_config(config, error, [&](File& f, std::string& err) { return f.set_raw(key, toml_value, err); });
}

bool Instance::set_text(const Setting& s, const std::string& value, std::string& error) {
    if (s.kind != ControlKind::Text) {
        error = s.label + " isn't a text setting.";
        return false;
    }
    if (utf8_length(value) > kMaxTextLength || has_control_character(value)) {
        error = s.label + " must be plain text of at most " + std::to_string(kMaxTextLength) + " characters.";
        return false;
    }
    return impl_->write(s, error, [&](File& f, std::string& err) { return f.set_string(s.text_key, value, err); });
}

bool Instance::reload() {
    // A change is a change of what the settings show, not of the file's bytes (a comment edited by hand is not one).
    const auto snapshot = [this] {
        std::string out;
        for (const Setting& s : impl_->manifest.settings) {
            const Value v = read(s);
            out += s.id + '\n' + std::to_string(impl_->enabled(s)) + '\n' + std::to_string(v.choice) + '\n' + v.dynamic + '\n' +
                   render_number({}, v.number) + '\n' + v.text + '\n' + std::to_string(v.known) + '\n';
            for (const std::string& k : v.keys) out += k + '\n';
        }
        return out;
    };
    const std::string before = snapshot();
    impl_->load_all();
    if (snapshot() == before) return false;
    ++impl_->generation;
    return true;
}

uint64_t Instance::generation() const { return impl_->generation; }

}  // namespace torecomp::overlay
