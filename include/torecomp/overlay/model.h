// SPDX-License-Identifier: MIT
//
// What the overlay shows and edits, read from the game's `recomplauncher.json` (the `config` and `settings` parts: the
// launcher's format, docs/MANIFEST.md). The overlay carries no setting of its own: a game, on any platform, says what
// can be configured by listing it in its manifest, and the launcher and the overlay show the same list.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace torecomp::overlay {

enum class ControlKind { Choices, Slider, Bindings, Text };
// How a Choices setting is drawn: two On/Off-like labels are a toggle, up to three short ones are side by side
// ("segmented"), otherwise one value with arrows; `control` in the manifest overrides the pick.
enum class ChoiceStyle { Toggle, Segmented, Dropdown };

struct Choice {
    std::string label;
    std::map<std::string, std::string> set;  // "table/key" -> TOML text of the value ("\"fit\"", "true", "1")
    std::string warning;                     // shown under the row, in the warning colour, while this choice is the current one (extension `warning`)
};

struct Slider {
    std::string key;
    double min = 0, max = 1, step = 0.01;
    std::string format = "%g";  // %g, %d or %.Nf
    bool percent = false;       // extension `percent`: the value is shown times 100 with a "%" (0.5 reads "50%")
};

struct BindingAction {
    std::string label;
    std::string key;  // "keyboard/a": where the names are written
    bool pad = false; // gamepad inputs rather than keyboard keys
};

struct Bindings {
    std::string separator = "|";                // joins the names in the file
    int max = 2;                                // names per action
    std::map<std::string, std::string> names;   // the launcher's name -> the file's own spelling
    std::vector<BindingAction> actions;
};

// Choices whose list only the running program knows (audio devices, gamepads): extension of the format, ignored by
// the launcher. Item i of Host::list(list) writes its name to `key`; the empty first entry (`empty_label`) writes "".
struct Dynamic {
    std::string list;         // "audio.devices"
    std::string key;          // "audio/device"
    std::string empty_label = "Default";
};

// A setting's texts in another language (extension `l10n`: { "fr": { "label": ..., "help": ..., "group": ...,
// "choices": [...], "empty_label": ... } }, ignored by the launcher). Every member is optional; what is missing is shown
// in the manifest's own language.
struct Localized {
    std::string label, help, group, empty_label;
    std::vector<std::string> choices;  // one label per choice, in order; shorter lists leave the rest untranslated
    std::vector<std::string> actions;  // bindings: one label per action, in order
    std::vector<std::string> warnings; // one `warning` per choice, in order
};

struct Setting {
    std::string id, label, help, group;
    std::string icon;          // a bindings setting: the device it is for ("keyboard" or "gamepad"; extension `icon`): bindings settings with an icon that share a `group` are shown as one list, one row a control
    std::string tab = "Game";  // Display, Graphics, Audio, Controls, Saves or Game
    std::string page;          // the overlay's page (extension `page`, see page_ids()); empty: the one of `tab`
    std::map<std::string, Localized> l10n;  // by language code ("fr")
    bool advanced = false;
    std::vector<std::string> needs;  // extension `requires` (a string or a list): host capabilities (Host::supports) the row needs; it is not shown when the host lacks one
    std::string config = "main";  // the config id the keys belong to; "args" = command line: the overlay does not edit it
    ControlKind kind = ControlKind::Choices;
    ChoiceStyle style = ChoiceStyle::Dropdown;
    std::vector<Choice> choices;
    std::optional<Dynamic> dynamic;
    Slider slider;
    Bindings bindings;
    std::string text_key;
    std::map<std::string, std::string> defaults;  // "table/key" -> TOML text, when the file lacks the key
    std::map<std::string, std::string> when;      // greyed out unless every key has this value
};

// The overlay's pages, in the order of its navigation: Display (video, speed, capture, audio), Controls (controls,
// language), Data (memory-card, quick-saves), Extras (mods, cheats, game). The Help page is the overlay's own.
const std::vector<std::string>& page_ids();
// The page a setting is shown on: its `page`, else the one its launcher tab maps to (Display and Graphics: video, Audio:
// audio, Controls: controls, Saves: memory-card, Game: game).
std::string page_of(const Setting& setting);

struct ConfigFile {
    std::string id;
    std::string format = "toml";           // "toml" (edited in place) or "json"
    std::vector<std::string> paths;        // with {data} {install} {home} {documents} {local} {config}; the first that exists
};

struct Manifest {
    std::vector<ConfigFile> configs;
    std::vector<Setting> settings;

    // Parses the JSON text of a recomplauncher.json. Fields the overlay does not know are ignored. False with a
    // message naming the setting when the manifest is invalid (duplicate ids, a setting with two control kinds, an
    // undeclared config, a slider with min >= max, ...), the launcher's own rules.
    static bool parse(const std::string& json, Manifest& out, std::string& error);
};

}  // namespace torecomp::overlay
