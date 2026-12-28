// SPDX-License-Identifier: MIT
// The manifests that ship with the library (packaging/) and the fixtures the tools are tested with
// (tests/fixtures/): they must parse, and a game that merged them must read and write its files as documented.
#include <algorithm>
#include <memory>

#include "test_util.h"

using namespace torecomp::overlay;

namespace tests {

#ifndef TOREC_PACKAGING_DIR
#error "TOREC_PACKAGING_DIR must point at packaging/"
#endif

static std::vector<std::string> ids_of(const Manifest& m) {
    std::vector<std::string> ids;
    for (const Setting& s : m.settings) ids.push_back(s.id);
    return ids;
}

static void test_shared_fragment() {
    const Manifest m = parse_ok(slurp(fs::path(TOREC_PACKAGING_DIR) / "settings-manifest.json"));
    CHECK((ids_of(m) == std::vector<std::string>{"aspect", "fullscreen", "vsync", "stats", "overlay_scale", "volume", "device", "glyphs",
                                                 "stick_deadzone", "overlay_language"}));
    CHECK(m.configs.size() == 2 && m.configs[0].id == "main" && m.configs[0].paths[0] == "{data}/settings.toml" &&
          m.configs[1].id == "input" && m.configs[1].paths[0] == "{data}/input.toml");

    CHECK(find_setting(m, "fullscreen").style == ChoiceStyle::Toggle && find_setting(m, "fullscreen").tab == "Display");
    CHECK(find_setting(m, "vsync").style == ChoiceStyle::Toggle);
    CHECK(find_setting(m, "aspect").style == ChoiceStyle::Dropdown && find_setting(m, "aspect").choices.size() == 6);
    const Setting& stats = find_setting(m, "stats");
    CHECK(stats.style == ChoiceStyle::Segmented && stats.choices.size() == 3 && stats.choices[1].set.at("video/stats") == "\"fps\"" &&
          stats.choices[2].set.at("video/stats") == "\"detailed\"");
    CHECK(page_of(stats) == "video" && stats.l10n.at("fr").choices.size() == 3);
    const Setting& scale = find_setting(m, "overlay_scale");
    CHECK(scale.slider.key == "overlay/scale" && scale.slider.percent && scale.slider.min == 0.75 && scale.slider.max == 1.5);
    const Setting& language = find_setting(m, "overlay_language");
    CHECK(page_of(language) == "language" && language.choices.size() == 2 && language.choices[1].set.at("overlay/language") == "\"fr\"");
    // The fragment is translated into French: every row has a label, and the choices as many labels as there are choices.
    for (const Setting& s : m.settings) {
        const auto fr = s.l10n.find("fr");
        CHECK(fr != s.l10n.end() && !fr->second.label.empty());
        if (fr != s.l10n.end() && !fr->second.choices.empty()) CHECK(fr->second.choices.size() == s.choices.size());
    }
    const Setting& volume = find_setting(m, "volume");
    CHECK(volume.tab == "Audio" && volume.slider.key == "audio/volume" && volume.slider.max == 1);

    const Setting& device = find_setting(m, "device");  // the extension: the list comes from the program
    CHECK(device.tab == "Audio" && device.dynamic && device.dynamic->list == "audio.devices" &&
          device.dynamic->key == "audio/device" && device.dynamic->empty_label == "System default");
    CHECK(device.kind == ControlKind::Choices && device.text_key == "audio/device");  // `text` is for the launcher

    const Setting& glyphs = find_setting(m, "glyphs");
    CHECK(glyphs.config == "input" && glyphs.tab == "Controls" && glyphs.choices.size() == 4 && glyphs.choices[3].label == "PlayStation");
    CHECK(find_setting(m, "stick_deadzone").config == "input" && find_setting(m, "stick_deadzone").advanced);

    // The platform's bindings are not in it; the GameCube ones are the second fragment.
    CHECK(std::none_of(m.settings.begin(), m.settings.end(), [](const Setting& s) { return s.kind == ControlKind::Bindings; }));
    const std::string alone = parse_error(slurp(fs::path(TOREC_PACKAGING_DIR) / "bindings-gamecube.json"));
    CHECK(contains(alone, "`keyboard`") && contains(alone, "`input` isn't declared"));  // it is merged into a manifest
}

static void test_features_fragment() {
    // Merged into the shared fragment it has the `input`/`main` configs it writes to.
    const Manifest base = parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "synced.json"));
    const auto S = [&](const char* id) -> const Setting& { return find_setting(base, id); };
    CHECK(page_of(S("speed_fast")) == "speed" && page_of(S("shortcuts_keys")) == "controls" && page_of(S("shortcuts_pad")) == "controls" && page_of(S("capture_quality")) == "capture");
    CHECK(page_of(S("card_copies")) == "memory-card");
    CHECK(S("gfx_texture_filter").choices[2].set.at("graphics/texture_filter") == "\"nearest\"" && S("gfx_anisotropy").choices[4].set.at("graphics/anisotropy") == "16");
    CHECK(S("gfx_integer").style == ChoiceStyle::Toggle && S("gfx_scaling").defaults.at("graphics/scaling") == "\"smooth\"");
    CHECK(S("gfx_internal_scale").choices.size() == 4 && S("gfx_internal_scale").choices[3].set.at("graphics/internal_scale") == "4");
    CHECK(S("gfx_scaling").choices[3].set.at("graphics/scaling") == "\"bicubic\"" && S("gfx_aa").choices[1].set.at("graphics/anti_aliasing") == "\"fxaa\"");
    CHECK(S("gfx_sharpen").choices[3].set.at("graphics/sharpen") == "1");
    CHECK(S("speed_fast").choices.size() == 4 && S("speed_fast").choices[3].set.at("speed/fast") == "8");
    CHECK(S("speed_slow").choices[2].set.at("speed/slow") == "0.1");
    CHECK(S("speed_audio").style == ChoiceStyle::Toggle && S("speed_audio").defaults.at("speed/audio") == "true");
    const Setting& keys = S("shortcuts_keys");
    CHECK(keys.kind == ControlKind::Bindings && keys.bindings.actions.size() == 5 && !keys.bindings.actions[0].pad && keys.icon == "keyboard" &&
          keys.defaults.at("speed/fast_key") == "Tab" && keys.bindings.names.at("Caps Lock") == "CapsLock" && keys.bindings.actions[4].key == "overlay/key" &&
          keys.defaults.at("overlay/key") == "F1");
    const Setting& pad = S("shortcuts_pad");
    CHECK(pad.bindings.actions.size() == 3 && pad.bindings.actions[0].pad && pad.icon == "gamepad" && pad.defaults.at("speed/fast_pad") == "R3" &&
          pad.bindings.actions[2].key == "overlay/pad" && pad.defaults.at("overlay/pad") == "Guide");
    CHECK(keys.defaults.at("capture/screenshot_key") == "F12" && keys.defaults.at("capture/video_key") == "F11" && keys.group == pad.group);
    // The aspect has the widescreen choices, with a warning, and the stretched ones without.
    const Setting& aspect = find_setting(base, "aspect");
    CHECK(aspect.choices.size() == 6 && aspect.choices[2].set.at("video/aspect") == "\"widescreen16x9\"" && !aspect.choices[2].warning.empty() &&
          !aspect.choices[3].warning.empty() && aspect.choices[4].warning.empty() && aspect.l10n.at("fr").warnings.size() == 6 && !aspect.l10n.at("fr").warnings[2].empty());
    CHECK(S("capture_quality").choices[1].set.at("capture/video_crf") == "23");
    // Every setting of the fragment is translated.
    size_t first = 0;
    while (first < base.settings.size() && base.settings[first].id != "gfx_internal_scale") ++first;
    CHECK(first + 18 <= base.settings.size() && base.settings[first + 17].id == "card_copies");  // the fragment's 18 settings, in a row
    for (size_t i = first; i < first + 18 && i < base.settings.size(); ++i) {
        const Setting& s = base.settings[i];
        const auto fr = s.l10n.find("fr");
        CHECK(fr != s.l10n.end() && !fr->second.label.empty() && !fr->second.help.empty() && !fr->second.group.empty());
        if (fr != s.l10n.end() && !s.choices.empty() && !fr->second.choices.empty()) CHECK(fr->second.choices.size() == s.choices.size());
        // The bindings' actions are translated too, one label for each.
        if (fr != s.l10n.end() && s.kind == ControlKind::Bindings) CHECK(fr->second.actions.size() == s.bindings.actions.size());
    }
}

static void test_merged_manifest() {
    const Manifest m = parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "synced.json"));  // unsynced.json + both fragments
    CHECK((ids_of(m) == std::vector<std::string>{"aspect", "fullscreen", "vsync", "stats", "overlay_scale", "volume", "device", "glyphs",
                                                 "stick_deadzone", "overlay_language", "keyboard", "gamepad", "gfx_internal_scale",
                                                 "gfx_texture_filter", "gfx_anisotropy", "gfx_scaling", "gfx_integer", "gfx_aa", "gfx_sharpen",
                                                 "gfx_depth_blur", "gfx_movie_deinterlace", "gfx_movie_upscale", "gfx_interpolation", "speed_fast", "speed_slow",
                                                 "speed_audio", "shortcuts_keys", "shortcuts_pad", "capture_quality", "card_copies",
                                                 "language"}));  // the game's own entry stays after
    CHECK(find_setting(m, "volume").slider.max == 1);  // the fragment replaced the game's older entry of the same id
    CHECK(m.configs.size() == 2 && m.configs[0].paths[0] == "{data}/settings.toml");

    const Setting& keyboard = find_setting(m, "keyboard");
    CHECK(keyboard.kind == ControlKind::Bindings && keyboard.bindings.actions.size() == 20 && keyboard.bindings.max == 2 &&
          keyboard.config == "input" && keyboard.bindings.names.at("Shift") == "Left Shift" &&
          keyboard.bindings.actions[0].key == "keyboard/a" && !keyboard.bindings.actions[0].pad);
    const Setting& gamepad = find_setting(m, "gamepad");
    CHECK(gamepad.bindings.actions.size() == 20 && gamepad.defaults.at("gamepad/cstick_up") == "Right Stick Up" && gamepad.icon == "gamepad" && std::all_of(gamepad.bindings.actions.begin(), gamepad.bindings.actions.end(),
                                                                [](const BindingAction& a) { return a.pad; }));
    CHECK(gamepad.defaults.at("gamepad/l") == "LT|LB");
    CHECK(keyboard.l10n.at("fr").actions.size() == 20 && keyboard.l10n.at("fr").actions[8] == "Croix haut" && gamepad.l10n.at("fr").actions.size() == 20);

    const Manifest old = parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "unsynced.json"));  // `inputs`, `prepare`... are ignored
    CHECK((ids_of(old) == std::vector<std::string>{"volume", "language"}) && find_setting(old, "volume").slider.max == 2);
}

static void test_a_game_with_the_fragments() {
    TempDir dir;
    spit(dir.path / "input.toml", "glyphs = \"Xbox\"\nstick_deadzone = 0.2\n[keyboard]\na = \"Return|Z\"\nl = \"Left Shift\"\n");
    Paths paths;
    paths.data = dir.path.string();
    Instance inst(parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "synced.json")), paths);
    const auto S = [&](const char* id) -> const Setting& { return find_setting(inst.manifest(), id); };

    // The defaults of the fragment, with no settings.toml.
    CHECK(inst.read(S("fullscreen")).choice == 0 && inst.read(S("vsync")).choice == 1 && inst.read(S("aspect")).choice == 0);
    CHECK(inst.read(S("overlay_scale")).number == 1.0 && inst.read(S("overlay_language")).choice == 0);
    CHECK(inst.raw("main", "overlay/language") == "\"en\"");
    CHECK(inst.read(S("stats")).choice == 0 && inst.read(S("volume")).number == 1.0);
    CHECK(inst.read(S("device")).known && inst.read(S("device")).dynamic.empty());
    CHECK(inst.read(S("language")).choice == 1);  // the game's own entry: its default is "en"
    CHECK(inst.raw("main", "video/stats") == "\"off\"");

    // input.toml.
    CHECK(inst.read(S("glyphs")).choice == 1);
    CHECK(inst.read(S("stick_deadzone")).number == 0.2);
    const Setting& keyboard = S("keyboard");
    const Setting& gamepad = S("gamepad");
    const auto key_of = [&](const Setting& s, const char* key) -> const BindingAction& {
        for (const BindingAction& a : s.bindings.actions) {
            if (a.key == key) return a;
        }
        ++g_failures;
        return s.bindings.actions[0];
    };
    CHECK((inst.keys(keyboard, key_of(keyboard, "keyboard/a")) == std::vector<std::string>{"Return", "Z"}));
    CHECK((inst.keys(keyboard, key_of(keyboard, "keyboard/l")) == std::vector<std::string>{"Shift"}));     // the file says Left Shift
    CHECK((inst.keys(keyboard, key_of(keyboard, "keyboard/dpad_up")) == std::vector<std::string>{"Up"}));  // default
    CHECK((inst.keys(gamepad, key_of(gamepad, "gamepad/l")) == std::vector<std::string>{"LT", "LB"}));     // default
    CHECK((inst.keys(gamepad, key_of(gamepad, "gamepad/a")) == std::vector<std::string>{"A"}));

    std::string error;
    CHECK(inst.select(S("glyphs"), 3, error));
    CHECK(inst.set_number(S("stick_deadzone"), 0.3, error));
    CHECK(inst.set_keys(keyboard, key_of(keyboard, "keyboard/a"), {"Ctrl", "Z"}, error));
    CHECK(!inst.set_keys(keyboard, key_of(keyboard, "keyboard/a"), {"A", "B", "C"}, error));
    CHECK(inst.set_keys(gamepad, key_of(gamepad, "gamepad/z"), {"RT"}, error));
    CHECK_TEXT(slurp(dir.path / "input.toml"),
               "glyphs = \"PlayStation\"\nstick_deadzone = 0.30\n[keyboard]\na = \"Left Ctrl|Z\"\nl = \"Left Shift\"\n\n[gamepad]\nz = \"RT\"\n");

    // settings.toml, created by the first change; the overlay's convention `video/stats`.
    CHECK(inst.select(S("stats"), 1, error));
    CHECK_TEXT(slurp(dir.path / "settings.toml"), "[video]\nstats = \"fps\"\n");
    CHECK(inst.raw("main", "video/stats") == "\"fps\"" && inst.read(S("stats")).choice == 1);
    CHECK(inst.select_dynamic(S("device"), "Speakers", error));
    CHECK_TEXT(slurp(dir.path / "settings.toml"), "[video]\nstats = \"fps\"\n\n[audio]\ndevice = \"Speakers\"\n");
}

// The emulation fragment (SFC, GBA, PS1, PSP players): each row names the host capability it needs, and writes the keys the
// engines read ([emulation], [video], [game], [keys], [pad]).
static void test_emulation_fragment() {
    const std::string body = slurp(fs::path(TOREC_PACKAGING_DIR) / "emulation-manifest.json");
    const std::string json = R"({"config":[{"id":"main","file":"{data}/settings.toml"}],)" + body.substr(body.find("\"settings\""));
    TempDir dir;
    Paths paths;
    paths.data = dir.path.string();
    Instance inst(parse_ok(json), paths);
    const auto S = [&](const char* id) -> const Setting& { return find_setting(inst.manifest(), id); };
    const auto needs = [&](const char* id) { return S(id).needs; };
    CHECK((needs("emu_speed") == std::vector<std::string>{"speed"}) && (needs("emu_pause") == std::vector<std::string>{"pause"}));
    CHECK((needs("emu_state_slot") == std::vector<std::string>{"states"}) && (needs("emu_resolution") == std::vector<std::string>{"resolution"}));
    CHECK((needs("emu_aspect") == std::vector<std::string>{"widescreen"}) && (needs("emu_language") == std::vector<std::string>{"language"}));
    for (const Setting& s : inst.manifest().settings) {
        CHECK(!s.needs.empty());  // nothing in it is shown by a host that declares nothing
        const auto fr = s.l10n.find("fr");
        CHECK(fr != s.l10n.end() && !fr->second.label.empty());
        if (fr != s.l10n.end() && !fr->second.choices.empty()) CHECK(fr->second.choices.size() == s.choices.size());
        if (fr != s.l10n.end() && !s.bindings.actions.empty()) CHECK(fr->second.actions.size() == s.bindings.actions.size());
    }

    // The defaults the engines must share when the file lacks the key.
    CHECK(inst.read(S("emu_speed")).choice == 0 && inst.read(S("emu_pause")).choice == 1 && inst.read(S("emu_resolution")).choice == 0);
    CHECK(inst.read(S("emu_aspect")).choice == 0 && inst.read(S("emu_state_slot")).choice == 0 && inst.read(S("emu_language")).choice == 0);
    CHECK(inst.raw("main", "emulation/pause_in_menu") == "true" && inst.raw("main", "emulation/state_slot") == "1");

    std::string error;
    CHECK(inst.select(S("emu_speed"), 2, error) && inst.select(S("emu_pause"), 0, error) && inst.select(S("emu_state_slot"), 3, error));
    CHECK(inst.select(S("emu_resolution"), 3, error) && inst.select(S("emu_aspect"), 1, error) && inst.select(S("emu_language"), 3, error));
    CHECK_TEXT(slurp(dir.path / "settings.toml"),
               "[emulation]\nspeed = 4\npause_in_menu = false\nstate_slot = 4\n\n[video]\nresolution = 4\naspect = \"wide\"\n\n[game]\nlanguage = \"fr\"\n");
    CHECK(inst.read(S("emu_language")).choice == 3 && inst.read(S("emu_state_slot")).choice == 3);

    // The controls sit in [keys] and [pad] with the other game controls; the speed and state controls are separate rows.
    const Setting& ff = S("emu_speed_keys");
    CHECK(ff.icon == "keyboard" && ff.bindings.actions.size() == 1 && ff.bindings.actions[0].key == "keys/fast_forward");
    CHECK((inst.keys(ff, ff.bindings.actions[0]) == std::vector<std::string>{"Tab"}));
    const Setting& st = S("emu_states_keys");
    CHECK((inst.keys(st, st.bindings.actions[0]) == std::vector<std::string>{"F5"}) && (inst.keys(st, st.bindings.actions[1]) == std::vector<std::string>{"F7"}));
    CHECK(inst.keys(S("emu_states_pad"), S("emu_states_pad").bindings.actions[0]).empty() && S("emu_states_pad").bindings.actions[0].pad);
    CHECK(inst.set_keys(st, st.bindings.actions[0], {"F6"}, error));
    CHECK(contains(slurp(dir.path / "settings.toml"), "[keys]\nstate_save = \"F6\"\n"));
}

void run_shipped_tests() {
    test_emulation_fragment();
    test_shared_fragment();
    test_features_fragment();
    test_merged_manifest();
    test_a_game_with_the_fragments();
}

}  // namespace tests
