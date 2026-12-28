// SPDX-License-Identifier: MIT
//
// The `config` and `settings` parts of a recomplauncher.json: a port of the launcher's settings/manifest.rs (same
// structural rules, same messages where they apply) plus the `dynamic` extension. Everything else in the file (the
// launcher's `inputs`, `start`, `prepare`, `saves`...) is not ours and is ignored.
#include <algorithm>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "number_format.h"
#include "torecomp/overlay/model.h"

namespace torecomp::overlay {

namespace {

using nlohmann::json;

constexpr const char* kTabs[] = {"Display", "Graphics", "Audio", "Controls", "Saves", "Game"};
constexpr const char* kArgs = "args";
constexpr size_t kSegmentedMaxChoices = 3;
constexpr size_t kSegmentedMaxLabel = 14;

struct Invalid : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[noreturn]] void fail(const std::string& message) { throw Invalid("Invalid recomplauncher.json: " + message); }

// A member that is present and not null (serde's Option: `null` is "absent").
const json* member(const json& object, const char* key) {
    const auto it = object.find(key);
    return it == object.end() || it->is_null() ? nullptr : &*it;
}

const json& object_at(const json& value, const std::string& where) {
    if (!value.is_object()) fail(where + " must be an object");
    return value;
}

std::optional<std::string> opt_string(const json& object, const char* key, const std::string& where) {
    const json* v = member(object, key);
    if (!v) return std::nullopt;
    if (!v->is_string()) fail(where + ": `" + key + "` must be a string");
    return v->get<std::string>();
}

std::string req_string(const json& object, const char* key, const std::string& where) {
    auto s = opt_string(object, key, where);
    if (!s) fail(where + ": `" + key + "` is missing");
    return *s;
}

bool opt_bool(const json& object, const char* key, const std::string& where) {
    const json* v = member(object, key);
    if (!v) return false;
    if (!v->is_boolean()) fail(where + ": `" + key + "` must be true or false");
    return v->get<bool>();
}

double req_number(const json& object, const char* key, const std::string& where) {
    const json* v = member(object, key);
    if (!v || !v->is_number()) fail(where + ": `" + key + "` must be a number");
    return v->get<double>();
}

// Strings, numbers and booleans are all kept as text: "true", "0.5", "1280".
std::map<std::string, std::string> scalar_map(const json& object, const char* key, const std::string& where) {
    std::map<std::string, std::string> out;
    const json* v = member(object, key);
    if (!v) return out;
    if (!v->is_object()) fail(where + ": `" + key + "` must be an object");
    for (const auto& [name, value] : v->items()) {
        if (value.is_string()) out[name] = value.get<std::string>();
        else if (value.is_number() || value.is_boolean()) out[name] = value.dump();
        else fail(where + ": the value of `" + name + "` must be a string, a number or a boolean, not " + value.dump());
    }
    return out;
}

size_t utf8_length(const std::string& s) {
    size_t n = 0;
    for (const unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return s;
}

// Two labels that read as off / on make a toggle; up to three short ones sit side by side; the rest is a dropdown.
ChoiceStyle auto_style(const std::vector<Choice>& choices) {
    static const char* const off_on[][2] = {{"off", "on"}, {"no", "yes"}, {"disabled", "enabled"}, {"false", "true"}};
    if (choices.size() == 2) {
        const std::string off = lower(choices[0].label), on = lower(choices[1].label);
        for (const auto& pair : off_on) {
            if (off == pair[0] && on == pair[1]) return ChoiceStyle::Toggle;
        }
    }
    if (choices.size() <= kSegmentedMaxChoices &&
        std::all_of(choices.begin(), choices.end(), [](const Choice& c) { return utf8_length(c.label) <= kSegmentedMaxLabel; })) {
        return ChoiceStyle::Segmented;
    }
    return ChoiceStyle::Dropdown;
}

Localized parse_localized(const json& value, const std::string& where) {
    const json& o = object_at(value, where);
    Localized l;
    l.label = opt_string(o, "label", where).value_or("");
    l.help = opt_string(o, "help", where).value_or("");
    l.group = opt_string(o, "group", where).value_or("");
    l.empty_label = opt_string(o, "empty_label", where).value_or("");
    for (const char* key : {"choices", "actions", "warnings"}) {
        const json* list = member(o, key);
        if (!list) continue;
        if (!list->is_array()) fail(where + ": `" + key + "` must be a list");
        std::vector<std::string>& into = std::string(key) == "choices" ? l.choices : std::string(key) == "actions" ? l.actions : l.warnings;
        for (const json& c : *list) {
            if (!c.is_string()) fail(where + ": every entry of `" + key + "` must be a string");
            into.push_back(c.get<std::string>());
        }
    }
    return l;
}

ConfigFile parse_config(const json& value, std::set<std::string>& seen) {
    const json& o = object_at(value, "a `config` entry");
    ConfigFile c;
    c.id = opt_string(o, "id", "a `config` entry").value_or("main");
    const std::string where = "config `" + c.id + "`";
    if (!seen.insert(c.id).second) fail(where + " is declared twice");

    const json* file = member(o, "file");
    if (!file) fail(where + ": `file` is missing");
    if (file->is_string()) {
        c.paths.push_back(file->get<std::string>());
    } else if (file->is_array()) {
        // `if` (a launcher condition) is not evaluated here: the first path whose folder exists is used.
        for (const json& candidate : *file) {
            c.paths.push_back(req_string(object_at(candidate, where + ": a `file` candidate"), "path", where));
        }
    } else {
        fail(where + ": `file` must be a path or a list of {path, if}");
    }
    if (c.paths.empty()) fail(where + ": `file` lists no path");

    const auto format = opt_string(o, "format", where);
    if (format) {
        if (*format == "ini") fail(where + ": the `ini` format isn't supported yet (use toml or json)");
        if (*format != "toml" && *format != "json") fail(where + ": unknown format `" + *format + "` (toml or json)");
        c.format = *format;
    } else {
        const std::string& path = c.paths.front();
        const size_t dot = path.find_last_of("./\\");
        const std::string ext = dot != std::string::npos && path[dot] == '.' ? path.substr(dot + 1) : "";
        if (ext != "toml" && ext != "json") fail(where + ": set `format` (toml or json)");
        c.format = ext;
    }
    return c;
}

Setting parse_setting(const json& value, const Manifest& manifest, const std::set<std::string>& advanced_groups) {
    const json& o = object_at(value, "a setting");
    Setting s;
    s.id = opt_string(o, "id", "a setting").value_or("");
    const std::string where = "setting `" + s.id + "`";
    s.label = req_string(o, "label", where);
    s.help = opt_string(o, "help", where).value_or("");
    s.group = opt_string(o, "group", where).value_or("");
    s.advanced = opt_bool(o, "advanced", where) || (!s.group.empty() && advanced_groups.count(s.group));
    s.defaults = scalar_map(o, "defaults", where);
    s.when = scalar_map(o, "when", where);

    const json* choices = member(o, "choices");
    const json* slider = member(o, "slider");
    const json* bindings = member(o, "bindings");
    const json* text = member(o, "text");
    const json* dynamic = member(o, "dynamic");
    // `dynamic` is the overlay's control; the launcher does not know it and needs one of its own, so a `dynamic`
    // setting should also carry `text` (the same key): the launcher then shows a text field, the overlay a list.
    const int controls = int(choices != nullptr) + int(slider != nullptr) + int(bindings != nullptr) + int(text != nullptr);
    if (dynamic) {
        if (choices || slider || bindings) fail(where + ": a `dynamic` setting can't also have `choices`, `slider` or `bindings` (only `text`, for the launcher)");
    } else if (controls != 1) {
        fail(where + ": needs exactly one of `choices`, `slider`, `bindings`, `text` or `dynamic`");
    }

    if (const auto icon = opt_string(o, "icon", where)) {
        if (*icon != "keyboard" && *icon != "gamepad") fail(where + ": unknown icon `" + *icon + "` (keyboard or gamepad)");
        if (controls != 1 || !member(o, "bindings")) fail(where + ": `icon` belongs to a `bindings` setting");
        s.icon = *icon;
    }
    if (const auto page = opt_string(o, "page", where)) {
        const std::vector<std::string>& ids = page_ids();
        if (std::find(ids.begin(), ids.end(), *page) == ids.end()) {
            std::string all;
            for (const std::string& p : ids) all += std::string(all.empty() ? "" : ", ") + p;
            fail(where + ": unknown page `" + *page + "` (one of " + all + ")");
        }
        s.page = *page;
    }
    if (const json* req = member(o, "requires")) {
        const auto capability = [&](const json& v) {
            if (!v.is_string() || v.get<std::string>().empty()) fail(where + ": `requires` is a capability name or a list of them");
            s.needs.push_back(v.get<std::string>());
        };
        if (req->is_array()) {
            for (const json& v : *req) capability(v);
        } else {
            capability(*req);
        }
    }
    if (const json* l10n = member(o, "l10n")) {
        const json& lo = object_at(*l10n, where + ": `l10n`");
        for (const auto& [lang, texts] : lo.items()) s.l10n[lang] = parse_localized(texts, where + ": `l10n." + lang + "`");
    }

    if (const auto tab = opt_string(o, "tab", where)) {
        if (std::find(std::begin(kTabs), std::end(kTabs), *tab) == std::end(kTabs)) {
            std::string all;
            for (const char* t : kTabs) all += std::string(all.empty() ? "" : ", ") + t;
            fail(where + ": unknown tab `" + *tab + "` (one of " + all + ")");
        }
        s.tab = *tab;
    }

    const auto target = opt_string(o, "in", where);
    s.config = target.value_or("main");
    const bool in_args = s.config == kArgs;
    if (!in_args &&
        std::none_of(manifest.configs.begin(), manifest.configs.end(), [&](const ConfigFile& c) { return c.id == s.config; })) {
        fail(where + ": config `" + s.config + "` isn't declared");
    }

    const auto control = opt_string(o, "control", where);
    if (!choices && control) fail(where + ": `control` only applies to `choices`");

    if (choices) {
        s.kind = ControlKind::Choices;
        if (!choices->is_array()) fail(where + ": `choices` must be a list");
        if (choices->empty()) fail(where + ": `choices` is empty");
        for (const json& item : *choices) {
            const json& co = object_at(item, where + ": a choice");
            Choice c;
            c.label = req_string(co, "label", where);
            c.set = scalar_map(co, "set", where);
            c.warning = opt_string(co, "warning", where).value_or("");
            s.choices.push_back(std::move(c));
        }
        if (in_args && std::any_of(s.choices.begin(), s.choices.end(), [](const Choice& c) { return !c.set.empty(); })) {
            fail(where + ": choices of an `args` setting use `args`, not `set`");
        }
        if (!in_args && std::any_of(s.choices.begin(), s.choices.end(), [](const Choice& c) { return c.set.empty(); })) {
            fail(where + ": every choice needs a `set`");
        }
        if (!control) s.style = auto_style(s.choices);
        else if (*control == "segmented") s.style = ChoiceStyle::Segmented;
        else if (*control == "dropdown") s.style = ChoiceStyle::Dropdown;
        else if (*control == "toggle") {
            if (s.choices.size() != 2) fail(where + ": a toggle needs exactly two choices");
            s.style = ChoiceStyle::Toggle;
        } else {
            fail(where + ": unknown control `" + *control + "`");
        }
    }

    if (dynamic) {
        s.kind = ControlKind::Choices;
        s.style = ChoiceStyle::Dropdown;
        const json& d = object_at(*dynamic, where + ": `dynamic`");
        Dynamic dyn;
        dyn.list = req_string(d, "list", where + ": `dynamic`");
        dyn.key = req_string(d, "key", where + ": `dynamic`");
        if (dyn.list.empty()) fail(where + ": `dynamic.list` is empty");
        if (dyn.key.empty()) fail(where + ": `dynamic.key` is empty");
        dyn.empty_label = opt_string(d, "empty_label", where + ": `dynamic`").value_or(dyn.empty_label);
        if (in_args) fail(where + ": a `dynamic` list can't go on the command line");
        s.dynamic = std::move(dyn);
    }

    if (slider) {
        s.kind = ControlKind::Slider;
        const json& so = object_at(*slider, where + ": `slider`");
        s.slider.min = req_number(so, "min", where);
        s.slider.max = req_number(so, "max", where);
        if (member(so, "step")) s.slider.step = req_number(so, "step", where);
        if (!(s.slider.min < s.slider.max && s.slider.step > 0)) fail(where + ": a slider needs min < max and step > 0");
        if (const auto format = opt_string(so, "format", where)) {
            if (!parse_number_format(*format)) fail(where + ": unsupported number format `" + *format + "`");
            s.slider.format = *format;
        }
        s.slider.percent = opt_bool(so, "percent", where);
        s.slider.key = opt_string(so, "key", where).value_or("");
        if (!in_args && s.slider.key.empty()) fail(where + ": a slider needs a `key`");
    }

    if (text) {
        if (!dynamic) s.kind = ControlKind::Text;  // with `dynamic`, the overlay draws the list; `text` is the launcher's
        s.text_key = opt_string(object_at(*text, where + ": `text`"), "key", where).value_or("");
        if (!in_args && s.text_key.empty()) fail(where + ": a text setting needs a `key`");
    }

    if ((slider || text) && in_args) {
        bool has_value = false;
        if (const json* args = member(o, "args"); args && args->is_array()) {
            for (const json& a : *args) has_value = has_value || (a.is_string() && a.get<std::string>().find("{value}") != std::string::npos);
        }
        if (!has_value) fail(where + ": an `args` slider or text needs `args` containing `{value}`");
    }

    if (bindings) {
        s.kind = ControlKind::Bindings;
        if (in_args) fail(where + ": key bindings can't go on the command line");
        const json& bo = object_at(*bindings, where + ": `bindings`");
        if (const auto sep = opt_string(bo, "separator", where)) {
            if (sep->empty()) fail(where + ": `bindings.separator` can't be empty");
            s.bindings.separator = *sep;
        }
        if (const json* max = member(bo, "max")) {
            if (!max->is_number_unsigned()) fail(where + ": `bindings.max` must be a whole number, at least 1");
            if (max->get<uint64_t>() < 1) fail(where + ": `bindings.max` must be at least 1");
            s.bindings.max = int(std::min<uint64_t>(max->get<uint64_t>(), 1000));
        }
        if (const json* names = member(bo, "names")) {
            if (!names->is_object()) fail(where + ": `bindings.names` must be an object");
            for (const auto& [ours, theirs] : names->items()) {
                if (!theirs.is_string()) fail(where + ": the name of `" + ours + "` must be a string");
                s.bindings.names[ours] = theirs.get<std::string>();
            }
        }
        const json* actions = member(bo, "actions");
        if (!actions || !actions->is_array()) fail(where + ": `bindings.actions` must be a list");
        if (actions->empty()) fail(where + ": `bindings.actions` is empty");
        for (const json& item : *actions) {
            const json& ao = object_at(item, where + ": a binding action");
            BindingAction a;
            a.label = req_string(ao, "label", where);
            a.key = req_string(ao, "key", where);
            a.pad = opt_bool(ao, "pad", where);
            if (a.key.empty()) fail(where + ": an action of `bindings.actions` has an empty `key`");
            s.bindings.actions.push_back(std::move(a));
        }
    }
    return s;
}

}  // namespace

const std::vector<std::string>& page_ids() {
    static const std::vector<std::string> ids = {"video", "speed", "capture", "audio",        "controls", "language",
                                                 "memory-card", "quick-saves", "mods", "cheats", "game"};
    return ids;
}

std::string page_of(const Setting& s) {
    if (!s.page.empty()) return s.page;
    if (s.tab == "Display" || s.tab == "Graphics") return "video";
    if (s.tab == "Audio") return "audio";
    if (s.tab == "Controls") return "controls";
    if (s.tab == "Saves") return "memory-card";
    return "game";
}

bool Manifest::parse(const std::string& text, Manifest& out, std::string& error) {
    try {
        const json doc = json::parse(text);
        if (!doc.is_object()) fail("the top level must be an object");

        Manifest m;
        std::set<std::string> config_ids;
        if (const json* configs = member(doc, "config")) {
            if (!configs->is_array()) fail("`config` must be a list");
            for (const json& c : *configs) m.configs.push_back(parse_config(c, config_ids));
        }

        std::set<std::string> advanced_groups;
        if (const json* groups = member(doc, "groups")) {
            if (!groups->is_array()) fail("`groups` must be a list");
            for (const json& g : *groups) {
                const json& go = object_at(g, "a group");
                if (opt_bool(go, "advanced", "group")) advanced_groups.insert(req_string(go, "id", "group"));
            }
        }

        if (const json* settings = member(doc, "settings")) {
            if (!settings->is_array()) fail("`settings` must be a list");
            std::set<std::string> ids;
            for (const json& item : *settings) {
                Setting s = parse_setting(item, m, advanced_groups);
                if (s.id.empty() || !ids.insert(s.id).second) fail("setting id `" + s.id + "` is empty or declared twice");
                m.settings.push_back(std::move(s));
            }
        }
        out = std::move(m);
        return true;
    } catch (const Invalid& e) {
        error = e.what();
    } catch (const nlohmann::json::exception& e) {
        error = std::string("Invalid recomplauncher.json: ") + e.what();
    }
    return false;
}

}  // namespace torecomp::overlay
