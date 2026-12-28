// SPDX-License-Identifier: MIT
// Manifest::parse: the launcher's structural rules, the choice styles and the `dynamic` extension.
#include <algorithm>

#include "test_util.h"

using namespace torecomp::overlay;

namespace tests {

#ifndef TOREC_FIXTURES_DIR
#error "TOREC_FIXTURES_DIR must point at tests/fixtures"
#endif

// One main config around `settings` (a JSON array body).
static std::string with_main(const std::string& settings, const std::string& extra_top = "") {
    return "{" + extra_top + R"("config":[{"file":"{data}/a.toml"}],"settings":[)" + settings + "]}";
}

static void test_valid_manifest() {
    const Manifest m = parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "controls.json"));
    CHECK(m.configs.size() == 2 && m.settings.size() == 10);
    CHECK(m.configs[0].id == "main" && m.configs[0].format == "toml" && m.configs[0].paths == std::vector<std::string>{"{data}/game.toml"});
    CHECK(m.configs[1].id == "extra" && m.configs[1].format == "json");  // from the extension

    const Setting& vsync = find_setting(m, "vsync");
    CHECK(vsync.kind == ControlKind::Choices && vsync.style == ChoiceStyle::Toggle && !vsync.dynamic);
    CHECK(vsync.tab == "Display" && vsync.group == "Frame rate" && vsync.config == "main");
    CHECK(vsync.choices.size() == 2 && vsync.choices[1].label == "On" && vsync.choices[1].set.at("vsync") == "true");
    CHECK(vsync.defaults.at("vsync") == "true");  // a boolean, kept as text

    const Setting& size = find_setting(m, "size");
    CHECK(size.style == ChoiceStyle::Dropdown && size.choices.size() == 4);
    CHECK(size.choices[1].set.at("window/width") == "1600" && size.choices[1].set.at("window/height") == "900");  // numbers
    CHECK(size.when.at("window/mode") == "windowed");

    const Setting& volume = find_setting(m, "volume");
    CHECK(volume.kind == ControlKind::Slider && volume.slider.key == "audio/volume" && volume.slider.min == 0 &&
          volume.slider.max == 1 && volume.slider.step == 0.05 && volume.slider.format == "%.2f");
    CHECK(volume.defaults.at("audio/volume") == "0.5");

    const Setting& name = find_setting(m, "name");
    CHECK(name.kind == ControlKind::Text && name.text_key == "player/name");

    const Setting& keys = find_setting(m, "keys");
    CHECK(keys.kind == ControlKind::Bindings && keys.bindings.separator == "|" && keys.bindings.max == 2);
    CHECK(keys.bindings.names.at("Return") == "Enter");
    CHECK(keys.bindings.actions.size() == 2 && keys.bindings.actions[0].key == "key.cross" && !keys.bindings.actions[0].pad &&
          keys.bindings.actions[1].pad);

    const Setting& profile = find_setting(m, "profile");
    CHECK(profile.config == "extra" && profile.tab == "Game");  // Game is the default tab

    CHECK(find_setting(m, "debug").config == "args" && find_setting(m, "debug").advanced);  // advanced by its group
    CHECK(!vsync.advanced);
    const Setting& sens = find_setting(m, "sens");
    CHECK(sens.config == "args" && sens.kind == ControlKind::Slider && sens.slider.key.empty());
}

static void test_dynamic() {
    const Manifest m = parse_ok(slurp(fs::path(TOREC_FIXTURES_DIR) / "controls.json"));
    const Setting& d = find_setting(m, "device");
    CHECK(d.kind == ControlKind::Choices && d.dynamic && d.choices.empty());
    CHECK(d.dynamic->list == "audio.devices" && d.dynamic->key == "audio/device" && d.dynamic->empty_label == "System default");
    CHECK(d.style == ChoiceStyle::Dropdown && d.tab == "Audio");
    CHECK(d.text_key == "audio/device");  // the launcher's control; the overlay draws the list (kind stays Choices)

    const Manifest def = parse_ok(with_main(R"({"id":"a","label":"A","dynamic":{"list":"gamepads","key":"input/pad"}})"));
    CHECK(def.settings[0].dynamic->empty_label == "Default");

    // `dynamic` accepts `text` (the launcher's control) and nothing else; alone it is accepted too (the launcher
    // would reject it, see docs/MANIFEST.md).
    const Manifest both = parse_ok(with_main(R"({"id":"a","label":"A","dynamic":{"list":"l","key":"k"},"text":{"key":"k"}})"));
    CHECK(both.settings[0].kind == ControlKind::Choices && both.settings[0].dynamic && both.settings[0].text_key == "k");
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","dynamic":{"list":"l","key":"k"},"choices":[{"label":"x","set":{"k":"1"}}]})")),
                   "can't also have"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","dynamic":{"list":"l","key":"k"},"slider":{"key":"k","min":0,"max":1,"step":1}})")),
                   "can't also have"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","dynamic":{"list":"l","key":"k"},"bindings":{"actions":[{"label":"x","key":"k"}]}})")),
                   "can't also have"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","dynamic":{"key":"k"}})")), "`list`"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","dynamic":{"list":"l","key":""}})")), "`dynamic.key`"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","in":"args","dynamic":{"list":"l","key":"k"}})")), "command line"));
    CHECK(contains(parse_error(with_main(R"({"id":"a","label":"A","control":"dropdown","dynamic":{"list":"l","key":"k"}})")),
                   "only applies to `choices`"));
}

static void test_pages_and_l10n() {
    const std::string tx = R"("text":{"key":"k"})";
    const Manifest m = parse_ok(with_main(
        R"({"id":"a","label":"A","tab":"Graphics",)" + tx + R"(},)" +
        R"({"id":"b","label":"B","tab":"Saves","page":"quick-saves",)" + tx + R"(},)" +
        R"({"id":"c","label":"C",)" + tx + R"(,"l10n":{"fr":{"label":"Cé","help":"Aide","group":"Groupe","empty_label":"Aucun"},"de":{}}},)" +
        R"({"id":"d","label":"D","choices":[{"label":"Off","set":{"k":"false"}},{"label":"On","set":{"k":"true"}}],)" +
        R"("l10n":{"fr":{"choices":["Arrêt","Marche"],"actions":["Un","Deux"]}}})"));
    // Without `page`, the launcher's tab picks the overlay's page; `page` wins over the tab.
    CHECK(page_of(find_setting(m, "a")) == "video");
    CHECK(page_of(find_setting(m, "b")) == "quick-saves");
    CHECK(page_of(find_setting(m, "c")) == "game");
    const Setting& c = find_setting(m, "c");
    CHECK(c.l10n.size() == 2 && c.l10n.at("fr").label == "Cé" && c.l10n.at("fr").help == "Aide" && c.l10n.at("fr").group == "Groupe" &&
          c.l10n.at("fr").empty_label == "Aucun" && c.l10n.at("de").label.empty());
    CHECK((find_setting(m, "d").l10n.at("fr").choices == std::vector<std::string>{"Arrêt", "Marche"}));
    CHECK((find_setting(m, "d").l10n.at("fr").actions == std::vector<std::string>{"Un", "Deux"}));
    for (const char* tab : {"Display", "Graphics", "Audio", "Controls", "Saves", "Game"}) {
        Setting s;
        s.tab = tab;
        const std::vector<std::string>& ids = page_ids();
        CHECK(std::find(ids.begin(), ids.end(), page_of(s)) != ids.end());  // every tab lands on a page that exists
    }
}

static void test_config_rules() {
    // `file` is a path or a list of {path, if}; the paths are kept, `if` is ignored.
    const Manifest m = parse_ok(
        R"({"config":[{"format":"toml","file":[{"path":"{install}/portable.toml","if":"{install}/portable.txt"},{"path":"{data}/game.toml"}]},
                      {"id":"input","file":"{data}/input.toml"}]})");
    CHECK((m.configs[0].paths == std::vector<std::string>{"{install}/portable.toml", "{data}/game.toml"}));
    CHECK(m.configs[0].id == "main" && m.configs[1].id == "input");  // main is the default id

    CHECK(contains(parse_error(R"({"config":[{"format":"ini","file":"x.ini"}]})"), "ini"));
    CHECK(contains(parse_error(R"({"config":[{"format":"yaml","file":"x.yaml"}]})"), "unknown format"));
    CHECK(contains(parse_error(R"({"config":[{"file":"{data}/a.cfg"}]})"), "set `format`"));
    CHECK(contains(parse_error(R"({"config":[{"format":"toml"}]})"), "`file` is missing"));
    CHECK(contains(parse_error(R"({"config":[{"id":"x","file":[]}]})"), "no path"));
    CHECK(contains(parse_error(R"({"config":[{"file":"{data}/a.toml"},{"file":"{data}/b.toml"}]})"), "declared twice"));
}

static void test_rejections() {
    struct Case {
        std::string manifest, expected;
    };
    const std::string text = R"("text":{"key":"k"})";
    const Case cases[] = {
        {"not json", "Invalid recomplauncher.json"},
        {"[]", "top level"},
        // one control kind per setting
        {with_main(R"({"id":"a","label":"A"})"), "exactly one of"},
        {with_main(R"({"id":"a","label":"A","text":{"key":"k"},"slider":{"key":"k","min":0,"max":1,"step":1}})"), "exactly one of"},
        // ids
        {with_main(R"({"id":"a","label":"A",)" + text + R"(},{"id":"a","label":"B",)" + text + "}"), "`a`"},
        {with_main(R"({"id":"","label":"A",)" + text + "}"), "empty or declared twice"},
        {with_main(R"({"id":"a",)" + text + "}"), "`label`"},
        // configs and tabs
        {with_main(R"({"id":"a","label":"A","in":"nowhere",)" + text + "}"), "isn't declared"},
        {with_main(R"({"id":"a","label":"A","tab":"Nope",)" + text + "}"), "unknown tab"},
        {with_main(R"({"id":"a","label":"A","page":"nope",)" + text + "}"), "unknown page"},
        {with_main(R"({"id":"a","label":"A","page":3,)" + text + "}"), "`page` must be a string"},
        {with_main(R"({"id":"a","label":"A","l10n":[],)" + text + "}"), "`l10n` must be an object"},
        {with_main(R"({"id":"a","label":"A","l10n":{"fr":{"choices":[1]}},)" + text + "}"), "must be a string"},
        {with_main(R"({"id":"a","label":"A","l10n":{"fr":{"actions":"x"}},)" + text + "}"), "`actions` must be a list"},
        // choices
        {with_main(R"({"id":"a","label":"A","choices":[]})"), "`choices` is empty"},
        {with_main(R"({"id":"a","label":"A","choices":[{"label":"x"}]})"), "needs a `set`"},
        {with_main(R"({"id":"a","label":"A","in":"args","choices":[{"label":"x","set":{"k":"1"}}]})"), "use `args`"},
        {with_main(R"({"id":"a","label":"A","control":"toggle","choices":[{"label":"x","set":{"k":"1"}}]})"), "exactly two"},
        {with_main(R"({"id":"a","label":"A","control":"knob","choices":[{"label":"x","set":{"k":"1"}}]})"), "unknown control"},
        {with_main(R"({"id":"a","label":"A","control":"toggle","slider":{"key":"k","min":0,"max":1,"step":1}})"), "only applies to `choices`"},
        {with_main(R"({"id":"a","label":"A","choices":[{"label":"x","set":{"k":[1]}}]})"), "must be a string, a number or a boolean"},
        {with_main(R"({"id":"a","label":"A","defaults":{"k":[1]},)" + text + "}"), "must be a string, a number or a boolean"},
        // sliders
        {with_main(R"({"id":"a","label":"A","slider":{"key":"k","min":1,"max":1,"step":1}})"), "min < max"},
        {with_main(R"({"id":"a","label":"A","slider":{"key":"k","min":0,"max":1,"step":0}})"), "step > 0"},
        {with_main(R"({"id":"a","label":"A","slider":{"key":"k","min":0,"max":1,"step":1,"format":"%s"}})"), "unsupported number format"},
        {with_main(R"({"id":"a","label":"A","slider":{"key":"k","min":0,"max":1,"step":1,"format":"%.11f"}})"), "unsupported number format"},
        {with_main(R"({"id":"a","label":"A","slider":{"min":0,"max":1,"step":1}})"), "needs a `key`"},
        {with_main(R"({"id":"a","label":"A","in":"args","slider":{"min":2,"max":1,"step":1},"args":["{value}"]})"), "min < max"},
        {with_main(R"({"id":"a","label":"A","in":"args","slider":{"min":0,"max":1,"step":1},"args":["--x"]})"), "{value}"},
        // text
        {with_main(R"({"id":"a","label":"A","text":{}})"), "needs a `key`"},
        // bindings
        {with_main(R"({"id":"a","label":"A","bindings":{"actions":[]}})"), "`bindings.actions` is empty"},
        {with_main(R"({"id":"a","label":"A","bindings":{"max":0,"actions":[{"label":"x","key":"k"}]}})"), "at least 1"},
        {with_main(R"({"id":"a","label":"A","bindings":{"max":-1,"actions":[{"label":"x","key":"k"}]}})"), "at least 1"},
        {with_main(R"({"id":"a","label":"A","bindings":{"separator":"","actions":[{"label":"x","key":"k"}]}})"), "separator"},
        {with_main(R"({"id":"a","label":"A","in":"args","bindings":{"actions":[{"label":"x","key":"k"}]}})"), "command line"},
        {with_main(R"({"id":"a","label":"A","bindings":{"actions":[{"label":"x"}]}})"), "`key`"},
    };
    for (const Case& c : cases) {
        const std::string error = parse_error(c.manifest);
        if (!contains(error, c.expected)) {
            std::fprintf(stderr, "wrong message for %s\n  got: %s\n  expected to contain: %s\n", c.manifest.c_str(), error.c_str(),
                         c.expected.c_str());
            ++g_failures;
        }
    }
    // Errors name the setting.
    CHECK(contains(parse_error(with_main(R"({"id":"volume","label":"A","slider":{"key":"k","min":1,"max":0,"step":1}})")), "`volume`"));
    CHECK(contains(parse_error(with_main(R"({"id":"keys","label":"A","bindings":{"actions":[]}})")), "`keys`"));

    // `null` is an absent field, extra fields are ignored.
    const Manifest m = parse_ok(with_main(R"({"id":"a","label":"A","help":null,"unknown":{"x":1},)" + text + "}"));
    CHECK(m.settings.size() == 1 && m.settings[0].help.empty());
}

// Two-or-more-choice manifest whose labels are given.
static ChoiceStyle style_of(const std::vector<std::string>& labels, const std::string& control = "") {
    std::string choices;
    for (size_t i = 0; i < labels.size(); ++i) {
        choices += std::string(i ? "," : "") + R"({"label":")" + labels[i] + R"(","set":{"k":")" + std::to_string(i) + R"("}})";
    }
    const std::string ctl = control.empty() ? "" : R"("control":")" + control + R"(",)";
    const Manifest m = parse_ok(with_main(R"({"id":"a","label":"A",)" + ctl + R"("choices":[)" + choices + "]}"));
    return m.settings.empty() ? ChoiceStyle::Dropdown : m.settings[0].style;
}

static void test_choice_styles() {
    CHECK(style_of({"Off", "On"}) == ChoiceStyle::Toggle);
    CHECK(style_of({"No", "Yes"}) == ChoiceStyle::Toggle);
    CHECK(style_of({"disabled", "ENABLED"}) == ChoiceStyle::Toggle);  // case does not matter
    CHECK(style_of({"False", "True"}) == ChoiceStyle::Toggle);
    CHECK(style_of({"On", "Off"}) == ChoiceStyle::Segmented);          // the first one is the off one
    CHECK(style_of({"Windowed", "Full screen"}) == ChoiceStyle::Segmented);
    CHECK(style_of({"A", "B", "C"}) == ChoiceStyle::Segmented);
    CHECK(style_of({"A", "B", "C", "D"}) == ChoiceStyle::Dropdown);
    CHECK(style_of({"12345678901234", "B"}) == ChoiceStyle::Segmented);  // 14 characters still fit
    CHECK(style_of({"123456789012345", "B"}) == ChoiceStyle::Dropdown);   // 15 do not
    CHECK(style_of({"Größe", "Fenster"}) == ChoiceStyle::Segmented);      // characters, not bytes
    // `control` overrides the pick.
    CHECK(style_of({"Off", "On"}, "dropdown") == ChoiceStyle::Dropdown);
    CHECK(style_of({"Low", "High"}, "toggle") == ChoiceStyle::Toggle);
    CHECK(style_of({"A", "B", "C", "D"}, "segmented") == ChoiceStyle::Segmented);
}

static void test_requires() {
    const std::string row = R"({"id":"a","label":"A","text":{"key":"a/b"})";
    CHECK(parse_ok(with_main(row + "}")).settings[0].needs.empty());  // a manifest without it behaves as before
    CHECK((parse_ok(with_main(row + R"(,"requires":"states"})")).settings[0].needs == std::vector<std::string>{"states"}));
    CHECK((parse_ok(with_main(row + R"(,"requires":["speed","pause"]})")).settings[0].needs == std::vector<std::string>{"speed", "pause"}));
    CHECK(contains(parse_error(with_main(row + R"(,"requires":3})")), "`requires`"));
    CHECK(contains(parse_error(with_main(row + R"(,"requires":["speed",""]})")), "`requires`"));
}

void run_manifest_tests() {
    test_requires();
    test_valid_manifest();
    test_dynamic();
    test_pages_and_l10n();
    test_config_rules();
    test_rejections();
    test_choice_styles();
}

}  // namespace tests
