// SPDX-License-Identifier: MIT
// Instance: reading every control kind from the files, writing one change in place, refusing what the launcher would
// refuse, reload() and generation(), JSON configs and the placement of the files.
#include <cmath>
#include <memory>

#include "test_util.h"

using namespace torecomp::overlay;

namespace tests {

static const char* const kGameToml =
    "# my settings\nvsync = true # keep on\nunknown = \"kept\"\n\n[window]\nmode = \"windowed\"\nwidth = 1600\nheight = 900\n\n"
    "[audio]\nvolume = 0.25\n";

static std::string controls_manifest() { return slurp(fs::path(TOREC_FIXTURES_DIR) / "controls.json"); }

static std::unique_ptr<Instance> open(const std::string& manifest, const fs::path& data, const fs::path& install = {}) {
    Paths p;
    p.data = data.string();
    p.install = install.string();
    return std::make_unique<Instance>(parse_ok(manifest), p);
}

static const Setting& S(const Instance& inst, const std::string& id) { return find_setting(inst.manifest(), id); }

static void test_reads_each_control_kind() {
    TempDir dir;
    spit(dir.path / "game.toml", kGameToml);
    const auto inst = open(controls_manifest(), dir.path);

    Value v = inst->read(S(*inst, "vsync"));
    CHECK(v.known && v.choice == 1);  // `true` is the second choice
    v = inst->read(S(*inst, "window"));
    CHECK(v.known && v.choice == 0);
    v = inst->read(S(*inst, "size"));  // two keys per choice, matched together
    CHECK(v.known && v.choice == 1);
    v = inst->read(S(*inst, "volume"));
    CHECK(v.known && v.number == 0.25);
    v = inst->read(S(*inst, "name"));  // not in the file, no default
    CHECK(!v.known && v.text.empty());
    v = inst->read(S(*inst, "device"));  // not in the file: the default `""`
    CHECK(v.known && v.dynamic.empty() && v.choice == -1);
    v = inst->read(S(*inst, "profile"));  // extra.json does not exist and nothing is its default
    CHECK(!v.known && v.choice == -1);
    v = inst->read(S(*inst, "debug"));  // command line: the launcher keeps it, not a file
    CHECK(!v.known && v.choice == -1);

    // Bindings: the file's value when present, else the default.
    const Setting& keys = S(*inst, "keys");
    CHECK((inst->keys(keys, keys.bindings.actions[0]) == std::vector<std::string>{"Space"}));
    CHECK((inst->keys(keys, keys.bindings.actions[1]) == std::vector<std::string>{"Cross"}));
    v = inst->read(keys);
    CHECK(v.known && v.keys.size() == 2 && v.keys[0] == "Space");

    CHECK(inst->enabled(S(*inst, "size")) && inst->enabled(S(*inst, "vsync")));
    CHECK(inst->generation() == 0);
}

static void test_missing_file_gives_the_defaults() {
    TempDir dir;  // no file at all
    const auto inst = open(controls_manifest(), dir.path);
    CHECK(inst->read(S(*inst, "vsync")).choice == 1);   // defaults: true
    CHECK(inst->read(S(*inst, "window")).choice == 0);  // "windowed"
    CHECK(inst->read(S(*inst, "size")).choice == 0);    // 1280 x 720
    CHECK(inst->read(S(*inst, "volume")).number == 0.5);
    CHECK(inst->enabled(S(*inst, "size")));             // `when` sees the default of a key another setting owns
    CHECK(inst->raw("main", "window/mode") == "\"windowed\"");  // raw() falls back to the manifest's default too
    CHECK(!inst->raw("main", "nothing/here") && !inst->raw("nowhere", "x"));
}

static void test_values_as_the_file_spells_them() {
    TempDir dir;
    // A literal string, a float for an integer, an exotic value that matches no choice.
    spit(dir.path / "game.toml", "vsync = true\n[window]\nmode = 'windowed'\nwidth = 1600.0\nheight = 900\n");
    auto inst = open(controls_manifest(), dir.path);
    CHECK(inst->read(S(*inst, "window")).choice == 0);
    CHECK(inst->read(S(*inst, "size")).choice == 1);

    spit(dir.path / "game.toml", "[window]\nmode = \"exotic\"\n");
    CHECK(inst->reload());
    const Value v = inst->read(S(*inst, "window"));
    CHECK(v.choice == -1 && v.known && v.text == "exotic");  // shown as it is
    CHECK(!inst->enabled(S(*inst, "size")));                   // `when` window/mode == windowed fails

    // Bindings: the file's spelling is shown with the launcher's names; an array and padding are read too.
    spit(dir.path / "game.toml", "\"key.cross\" = \" Enter | Mouse Left \"\n\"key.pad\" = [\"Circle\", \"F5\"]\n");
    CHECK(inst->reload());
    const Setting& keys = S(*inst, "keys");
    CHECK((inst->keys(keys, keys.bindings.actions[0]) == std::vector<std::string>{"Return", "Mouse Left"}));
    CHECK((inst->keys(keys, keys.bindings.actions[1]) == std::vector<std::string>{"Circle", "F5"}));
}

static void test_when_blocks_writing() {
    TempDir dir;
    spit(dir.path / "game.toml", "[window]\nmode = \"fullscreen\"\n");
    const auto inst = open(controls_manifest(), dir.path);
    CHECK(!inst->enabled(S(*inst, "size")));
    std::string error;
    CHECK(!inst->select(S(*inst, "size"), 0, error) && contains(error, "isn't available"));
    CHECK(slurp(dir.path / "game.toml") == "[window]\nmode = \"fullscreen\"\n");
    CHECK(inst->generation() == 0);
}

static void test_writing_keeps_comments_order_and_unknown_keys() {
    TempDir dir;
    spit(dir.path / "game.toml", kGameToml);
    const auto inst = open(controls_manifest(), dir.path);
    std::string error;
    CHECK(inst->select(S(*inst, "vsync"), 0, error));
    CHECK(inst->select(S(*inst, "window"), 2, error));
    CHECK(inst->set_number(S(*inst, "volume"), 0.7, error));
    CHECK_TEXT(slurp(dir.path / "game.toml"),
               "# my settings\nvsync = false # keep on\nunknown = \"kept\"\n\n[window]\nmode = \"fullscreen\"\nwidth = 1600\nheight = 900\n\n"
               "[audio]\nvolume = 0.70\n");
    CHECK(inst->generation() == 3);
    CHECK(inst->read(S(*inst, "vsync")).choice == 0 && inst->read(S(*inst, "window")).choice == 2);  // the new values are read
    CHECK(inst->read(S(*inst, "volume")).number == 0.7);
}

static void test_a_choice_with_several_keys_creates_the_file() {
    TempDir dir;  // no folder even: the data folder is created
    const fs::path data = dir.path / "not" / "yet";
    const auto inst = open(controls_manifest(), data);
    std::string error;
    CHECK(inst->select(S(*inst, "size"), 2, error));
    CHECK_TEXT(slurp(data / "game.toml"), "[window]\nheight = 1080\nwidth = 1920\n");
    CHECK(inst->read(S(*inst, "size")).choice == 2);
    CHECK(!fs::exists(data / "game.toml.tmp"));
}

static void test_text_bindings_and_dynamic() {
    {
        TempDir dir;
        spit(dir.path / "game.toml", kGameToml);
        const auto inst = open(controls_manifest(), dir.path);
        std::string error;
        const std::string name = "Yuri \"the\" Lowell";
        CHECK(inst->set_text(S(*inst, "name"), name, error));
        CHECK_TEXT(slurp(dir.path / "game.toml"), std::string(kGameToml) + "\n[player]\nname = \"Yuri \\\"the\\\" Lowell\"\n");
        const Value v = inst->read(S(*inst, "name"));
        CHECK(v.known && v.text == name);
    }
    {
        TempDir dir;
        spit(dir.path / "game.toml", kGameToml);
        const auto inst = open(controls_manifest(), dir.path);
        const Setting& keys = S(*inst, "keys");
        std::string error;
        // "Return" is the launcher's name; the file says "Enter" (`names`). Joined by the separator, top-level quoted key.
        CHECK(inst->set_keys(keys, keys.bindings.actions[0], {"Return", "Mouse Left"}, error));
        CHECK_TEXT(slurp(dir.path / "game.toml"),
                   "# my settings\nvsync = true # keep on\nunknown = \"kept\"\n\"key.cross\" = \"Enter|Mouse Left\"\n\n[window]\nmode = \"windowed\"\n"
                   "width = 1600\nheight = 900\n\n[audio]\nvolume = 0.25\n");
        CHECK((inst->keys(keys, keys.bindings.actions[0]) == std::vector<std::string>{"Return", "Mouse Left"}));  // and back
        CHECK((inst->keys(keys, keys.bindings.actions[1]) == std::vector<std::string>{"Cross"}));                 // untouched: default
        CHECK(inst->set_keys(keys, keys.bindings.actions[0], {}, error));  // unbound
        CHECK(inst->keys(keys, keys.bindings.actions[0]).empty());
        CHECK(contains(slurp(dir.path / "game.toml"), "\"key.cross\" = \"\"\n"));
    }
    {
        // A key the file spells without quotes is edited in place, in the file's spelling.
        TempDir dir;
        spit(dir.path / "game.toml", "key.cross = \"A\" # mine\n");
        const auto inst = open(controls_manifest(), dir.path);
        const Setting& keys = S(*inst, "keys");
        std::string error;
        CHECK((inst->keys(keys, keys.bindings.actions[0]) == std::vector<std::string>{"A"}));
        CHECK(inst->set_keys(keys, keys.bindings.actions[0], {"B"}, error));
        CHECK_TEXT(slurp(dir.path / "game.toml"), "key.cross = \"B\" # mine\n");
    }
    {
        TempDir dir;
        spit(dir.path / "game.toml", kGameToml);
        const auto inst = open(controls_manifest(), dir.path);
        const Setting& device = S(*inst, "device");
        std::string error;
        CHECK(inst->select_dynamic(device, "Speakers (USB)", error));
        CHECK_TEXT(slurp(dir.path / "game.toml"), std::string(kGameToml) + "device = \"Speakers (USB)\"\n");
        Value v = inst->read(device);
        CHECK(v.known && v.dynamic == "Speakers (USB)");
        CHECK(inst->select_dynamic(device, "", error));  // the system's default
        v = inst->read(device);
        CHECK(v.known && v.dynamic.empty());
        CHECK(contains(slurp(dir.path / "game.toml"), "device = \"\"\n"));
        CHECK(!inst->select_dynamic(S(*inst, "vsync"), "x", error) && contains(error, "isn't a list"));
        // The `text` part is the launcher's control: the overlay does not write through it.
        const std::string before = slurp(dir.path / "game.toml");
        CHECK(!inst->set_text(device, "Other", error) && contains(error, "isn't a text"));
        CHECK(slurp(dir.path / "game.toml") == before && inst->read(device).dynamic.empty());
    }
}

static void test_refused_writes_leave_the_file_alone() {
    TempDir dir;
    spit(dir.path / "game.toml", kGameToml);
    const auto inst = open(controls_manifest(), dir.path);
    const Setting& keys = S(*inst, "keys");
    const BindingAction& cross = keys.bindings.actions[0];

    std::string error;
    const auto refused = [&](bool ok, const std::string& expected) {
        if (ok || !contains(error, expected)) {
            std::fprintf(stderr, "expected a refusal containing \"%s\", got \"%s\" (ok=%d)\n", expected.c_str(), error.c_str(), int(ok));
            ++g_failures;
        }
        error.clear();
    };
    refused(inst->set_number(S(*inst, "volume"), 1.5, error), "between 0 and 1");
    refused(inst->set_number(S(*inst, "volume"), -0.5, error), "between 0 and 1");
    refused(inst->set_number(S(*inst, "volume"), std::nan(""), error), "between");
    refused(inst->select(S(*inst, "vsync"), 9, error), "doesn't exist");
    refused(inst->select(S(*inst, "vsync"), -1, error), "doesn't exist");
    refused(inst->select(S(*inst, "volume"), 0, error), "has no choices");
    refused(inst->select(S(*inst, "device"), 0, error), "has no choices");
    refused(inst->set_number(S(*inst, "vsync"), 1, error), "isn't a slider");
    refused(inst->set_text(S(*inst, "vsync"), "x", error), "isn't a text");
    refused(inst->set_text(S(*inst, "name"), "a\nb", error), "plain text");
    refused(inst->set_text(S(*inst, "name"), std::string(257, 'x'), error), "at most 256");
    refused(inst->set_keys(keys, cross, {"A", "B", "C"}, error), "at most 2");
    refused(inst->set_keys(keys, cross, {"A", "A"}, error), "twice");
    refused(inst->set_keys(keys, cross, {"A", ""}, error), "can't be empty");
    refused(inst->set_keys(keys, cross, {"A|B"}, error), "isn't a key");
    refused(inst->set_keys(keys, BindingAction{"Nope", "key.zzz", false}, {"A"}, error), "unknown action");
    refused(inst->set_keys(S(*inst, "vsync"), cross, {"A"}, error), "no key bindings");
    refused(inst->select(S(*inst, "debug"), 1, error), "launcher");  // `args`: not ours to write
    refused(inst->set_number(S(*inst, "sens"), 1.0, error), "launcher");

    CHECK(slurp(dir.path / "game.toml") == kGameToml);
    CHECK(!fs::exists(dir.path / "extra.json"));
    CHECK(inst->generation() == 0);

    // A text of exactly 256 characters (not bytes) is fine.
    std::string wide;
    for (int i = 0; i < 256; ++i) wide += "é";
    CHECK(inst->set_text(S(*inst, "name"), wide, error));
}

static const char* const kSliders = R"({"config":[{"file":"{data}/s.toml"}],"settings":[
  {"id":"fine","label":"Fine","slider":{"key":"a/fine","min":0,"max":1,"step":0.05,"format":"%.2f"}},
  {"id":"coarse","label":"Coarse","slider":{"key":"a/coarse","min":0,"max":1,"step":0.6}},
  {"id":"int","label":"Int","slider":{"key":"b/n","min":1,"max":10,"step":1,"format":"%d"}},
  {"id":"top","label":"Top","slider":{"key":"top","min":0,"max":100,"step":0.1}}]})";

static void test_slider_rounding_and_clamping() {
    TempDir dir;
    const auto inst = open(kSliders, dir.path);
    std::string error;
    const auto number = [&](const char* id) { return inst->read(S(*inst, id)).number; };

    CHECK(inst->set_number(S(*inst, "fine"), 0.52, error) && number("fine") == 0.5);  // on the step grid
    CHECK(contains(slurp(dir.path / "s.toml"), "fine = 0.50\n"));                     // %.2f
    CHECK(inst->set_number(S(*inst, "fine"), 0.7, error) && number("fine") == 0.7);   // not 0.7000000000000001
    CHECK(contains(slurp(dir.path / "s.toml"), "fine = 0.70\n"));
    CHECK(inst->set_number(S(*inst, "fine"), 1.0000000001, error) && number("fine") == 1.0);  // arithmetic noise at the end
    CHECK(!inst->set_number(S(*inst, "fine"), 1.01, error) && !inst->set_number(S(*inst, "fine"), -0.01, error));

    // 1.0 / 0.6 rounds to 2 steps = 1.2: held to the maximum. %g writes `1`.
    CHECK(inst->set_number(S(*inst, "coarse"), 1.0, error) && number("coarse") == 1.0);
    CHECK(contains(slurp(dir.path / "s.toml"), "coarse = 1\n"));
    CHECK(inst->set_number(S(*inst, "coarse"), 0.1, error) && number("coarse") == 0.0);  // rounds down to the minimum

    CHECK(inst->set_number(S(*inst, "int"), 4.4, error) && number("int") == 4.0);  // %d
    CHECK(contains(slurp(dir.path / "s.toml"), "n = 4\n"));
    CHECK(inst->set_number(S(*inst, "int"), 4.6, error) && number("int") == 5.0);
    CHECK(inst->set_number(S(*inst, "int"), 10, error) && number("int") == 10.0);
    CHECK(inst->set_number(S(*inst, "top"), 33.3, error) && number("top") == 33.3);  // %g: the shortest text
    CHECK(contains(slurp(dir.path / "s.toml"), "top = 33.3\n"));
    // The top-level key is written before the tables.
    CHECK(slurp(dir.path / "s.toml").rfind("top = 33.3", 0) == 0);
}

static void test_reload_and_generation() {
    TempDir dir;
    spit(dir.path / "game.toml", kGameToml);
    const auto inst = open(controls_manifest(), dir.path);
    CHECK(!inst->reload() && inst->generation() == 0);  // nothing changed

    // The launcher changes a value.
    spit(dir.path / "game.toml", std::string(kGameToml).replace(std::string(kGameToml).find("vsync = true"), 12, "vsync = false"));
    CHECK(inst->read(S(*inst, "vsync")).choice == 1);  // the instance has not looked yet
    CHECK(inst->reload() && inst->generation() == 1);
    CHECK(inst->read(S(*inst, "vsync")).choice == 0);
    CHECK(!inst->reload() && inst->generation() == 1);

    // A comment or an unknown key is not a change of the settings.
    spit(dir.path / "game.toml", "# other words\nvsync = false\nsomething = 1\n[window]\nmode = \"windowed\"\nwidth = 1600\nheight = 900\n"
                                 "[audio]\nvolume = 0.25\n");
    CHECK(!inst->reload() && inst->generation() == 1);

    // A write is a change.
    std::string error;
    CHECK(inst->select(S(*inst, "vsync"), 1, error) && inst->generation() == 2);

    // A write keeps what the launcher changed since the last read: the file is read again first.
    spit(dir.path / "game.toml", slurp(dir.path / "game.toml") + "[launcher]\nadded = 1\n");
    CHECK(inst->select(S(*inst, "vsync"), 0, error));
    CHECK(contains(slurp(dir.path / "game.toml"), "added = 1\n") && contains(slurp(dir.path / "game.toml"), "vsync = false"));

    // The file appears or goes away.
    fs::remove(dir.path / "game.toml");
    CHECK(inst->reload());
    CHECK(inst->read(S(*inst, "vsync")).choice == 1);  // back to the default
}

static void test_write_failure_changes_nothing() {
    TempDir dir;
    spit(dir.path / "blocker", "a file where the data folder should be");
    const auto inst = open(controls_manifest(), dir.path / "blocker" / "data");
    std::string error;
    CHECK(!inst->select(S(*inst, "vsync"), 0, error) && !error.empty());
    CHECK(inst->generation() == 0);
    CHECK(inst->read(S(*inst, "vsync")).choice == 1);  // still the default
    CHECK(slurp(dir.path / "blocker") == "a file where the data folder should be");
}

static void test_json_config() {
    TempDir dir;
    const auto inst = open(controls_manifest(), dir.path);
    spit(dir.path / "extra.json", "{\"zeta\": 1, \"profile\": \"low\"}");
    CHECK(inst->reload());
    CHECK(inst->read(S(*inst, "profile")).choice == 0);
    std::string error;
    CHECK(inst->select(S(*inst, "profile"), 1, error));
    CHECK_TEXT(slurp(dir.path / "extra.json"), "{\n  \"zeta\": 1,\n  \"profile\": \"high\"\n}\n");  // order kept
    CHECK(inst->read(S(*inst, "profile")).choice == 1);
    CHECK(inst->raw("extra", "profile") == "\"high\"");

    // Nested paths, every control kind, arrays of names.
    const char* manifest = R"({"config":[{"id":"main","file":"{data}/s.json"}],"settings":[
      {"id":"mode","label":"Mode","choices":[{"label":"Fit","set":{"video/mode":"\"fit\""}},{"label":"Stretch","set":{"video/mode":"\"stretch\""}}]},
      {"id":"port","label":"Port","slider":{"key":"net/port","min":1,"max":65535,"step":1,"format":"%d"}},
      {"id":"name","label":"Name","text":{"key":"player"}},
      {"id":"dev","label":"Device","dynamic":{"list":"audio.devices","key":"audio/device"}},
      {"id":"keys","label":"Keys","bindings":{"names":{"Return":"Enter"},"actions":[{"label":"A","key":"keys/a"},{"label":"B","key":"keys/b"}]}}]})";
    TempDir dir2;
    spit(dir2.path / "s.json", "{\"zeta\": 1, \"video\": {\"mode\": \"stretch\"}, \"keys\": {\"b\": [\"X\", \"Y\"]}}");
    const auto j = open(manifest, dir2.path);
    const Setting& keys = S(*j, "keys");
    CHECK(j->read(S(*j, "mode")).choice == 1);
    CHECK((j->keys(keys, keys.bindings.actions[1]) == std::vector<std::string>{"X", "Y"}));  // an array
    CHECK(j->keys(keys, keys.bindings.actions[0]).empty());

    CHECK(j->select(S(*j, "mode"), 0, error));
    CHECK(j->set_number(S(*j, "port"), 8080, error));
    CHECK(j->set_text(S(*j, "name"), "Yuri", error));
    CHECK(j->select_dynamic(S(*j, "dev"), "USB", error));
    CHECK(j->set_keys(keys, keys.bindings.actions[0], {"Return", "Z"}, error));
    CHECK_TEXT(slurp(dir2.path / "s.json"),
               "{\n  \"zeta\": 1,\n  \"video\": {\n    \"mode\": \"fit\"\n  },\n  \"keys\": {\n    \"b\": [\n      \"X\",\n      \"Y\"\n    ],\n"
               "    \"a\": \"Enter|Z\"\n  },\n  \"net\": {\n    \"port\": 8080\n  },\n  \"player\": \"Yuri\",\n  \"audio\": {\n"
               "    \"device\": \"USB\"\n  }\n}\n");
    CHECK(j->read(S(*j, "mode")).choice == 0 && j->read(S(*j, "port")).number == 8080 && j->read(S(*j, "name")).text == "Yuri");
    CHECK(j->read(S(*j, "dev")).dynamic == "USB");
    CHECK((j->keys(keys, keys.bindings.actions[0]) == std::vector<std::string>{"Return", "Z"}));

    // A file that is not JSON: reads give the defaults, writes are refused and leave it alone.
    TempDir dir3;
    spit(dir3.path / "s.json", "{ not json");
    const auto bad = open(manifest, dir3.path);
    CHECK(bad->read(S(*bad, "mode")).choice == -1);
    CHECK(!bad->select(S(*bad, "mode"), 0, error) && contains(error, "isn't valid JSON"));
    CHECK(slurp(dir3.path / "s.json") == "{ not json");
}

static void test_where_the_file_is() {
    const char* manifest = R"({"config":[{"format":"toml","file":[
        {"path":"{install}/portable/game.toml","if":"{install}/portable.txt"},
        {"path":"{data}/game.toml"}]}],
      "settings":[{"id":"a","label":"A","text":{"key":"k"}}]})";
    TempDir dir;
    const fs::path install = dir.path / "install", data = dir.path / "data";
    fs::create_directories(install);
    fs::create_directories(data);  // both folders: the second candidate is the first one whose folder exists
    const auto inst = open(manifest, data, install);
    std::string error;
    // The first listed path whose folder exists (else the first one that can be used).
    CHECK(inst->set_text(S(*inst, "a"), "x", error));
    CHECK(slurp(data / "game.toml") == "k = \"x\"\n");
    CHECK(!fs::exists(install / "portable"));

    fs::create_directories(install / "portable");
    spit(install / "portable" / "game.toml", "k = \"z\"\n");
    CHECK(inst->reload());  // the first candidate's folder exists now
    CHECK(inst->read(S(*inst, "a")).text == "z");
    CHECK(inst->set_text(S(*inst, "a"), "y", error));
    CHECK(slurp(install / "portable" / "game.toml") == "k = \"y\"\n");
    CHECK(slurp(data / "game.toml") == "k = \"x\"\n");

    // A placeholder that has no value or does not exist: the setting reads its default, writing says why.
    const char* odd = R"({"config":[{"file":"{input:game}/a.toml"}],"settings":[{"id":"a","label":"A","text":{"key":"k"},"defaults":{"k":"fallback"}}]})";
    const auto unknown = open(odd, data);
    CHECK(unknown->read(S(*unknown, "a")).text == "fallback");
    CHECK(!unknown->set_text(S(*unknown, "a"), "x", error) && contains(error, "{input:game}"));
    const char* home = R"({"config":[{"file":"{home}/a.toml"}],"settings":[{"id":"a","label":"A","text":{"key":"k"}}]})";
    const auto no_home = open(home, data);  // Paths::home is empty
    CHECK(!no_home->set_text(S(*no_home, "a"), "x", error) && contains(error, "{home}"));

    // Every placeholder.
    Paths p;
    p.data = (dir.path / "d").string();
    p.install = (dir.path / "i").string();
    p.home = (dir.path / "h").string();
    p.documents = (dir.path / "docs").string();
    p.local = (dir.path / "l").string();
    p.config = (dir.path / "c").string();
    const char* all = R"({"config":[{"id":"main","file":"{data}/a.toml"},{"id":"b","file":"{install}/b.toml"},{"id":"c","file":"{home}/c.toml"},
        {"id":"d","file":"{documents}/d.toml"},{"id":"e","file":"{local}/e.toml"},{"id":"f","file":"{config}/f.toml"}],
      "settings":[{"id":"a","label":"A","text":{"key":"k"}},{"id":"b","label":"B","in":"b","text":{"key":"k"}},{"id":"c","label":"C","in":"c","text":{"key":"k"}},
        {"id":"d","label":"D","in":"d","text":{"key":"k"}},{"id":"e","label":"E","in":"e","text":{"key":"k"}},{"id":"f","label":"F","in":"f","text":{"key":"k"}}]})";
    Instance every(parse_ok(all), p);
    for (const char* id : {"a", "b", "c", "d", "e", "f"}) CHECK(every.set_text(S(every, id), id, error));
    CHECK(fs::exists(dir.path / "d" / "a.toml") && fs::exists(dir.path / "i" / "b.toml") && fs::exists(dir.path / "h" / "c.toml") &&
          fs::exists(dir.path / "docs" / "d.toml") && fs::exists(dir.path / "l" / "e.toml") && fs::exists(dir.path / "c" / "f.toml"));
}

static void test_set_raw_for_state_no_setting_describes() {
    TempDir dir;
    spit(dir.path / "game.toml", kGameToml);
    const auto inst = open(controls_manifest(), dir.path);
    std::string error;
    const uint64_t before = inst->generation();
    CHECK(inst->set_raw("main", "cheats/enabled", "\"a|b\"", error));
    CHECK(inst->generation() > before);
    CHECK(inst->raw("main", "cheats/enabled") == "\"a|b\"");
    CHECK(inst->set_raw("main", "cheats/enabled", "\"a\"", error));  // replaced in place
    CHECK_TEXT(slurp(dir.path / "game.toml"),
               std::string(kGameToml) + "\n[cheats]\nenabled = \"a\"\n");
    // Refused: an undeclared config, a missing key or a value that is not one line.
    const std::string text = slurp(dir.path / "game.toml");
    CHECK(!inst->set_raw("nowhere", "k", "1", error) && contains(error, "isn't declared"));
    CHECK(!inst->set_raw("main", "", "1", error));
    CHECK(!inst->set_raw("main", "k", "1\n2", error));
    CHECK_TEXT(slurp(dir.path / "game.toml"), text);
}

static void test_crlf_files_stay_crlf() {
    TempDir dir;
    spit(dir.path / "game.toml", "vsync = true\r\n[audio]\r\nvolume = 0.25\r\n");
    const auto inst = open(controls_manifest(), dir.path);
    std::string error;
    CHECK(inst->select(S(*inst, "vsync"), 0, error));
    CHECK(inst->set_number(S(*inst, "volume"), 0.5, error));
    CHECK(inst->select_dynamic(S(*inst, "device"), "Out", error));
    CHECK_TEXT(slurp(dir.path / "game.toml"), "vsync = false\r\n[audio]\r\nvolume = 0.50\r\ndevice = \"Out\"\r\n");
}

void run_instance_tests() {
    test_reads_each_control_kind();
    test_missing_file_gives_the_defaults();
    test_values_as_the_file_spells_them();
    test_when_blocks_writing();
    test_writing_keeps_comments_order_and_unknown_keys();
    test_a_choice_with_several_keys_creates_the_file();
    test_text_bindings_and_dynamic();
    test_refused_writes_leave_the_file_alone();
    test_slider_rounding_and_clamping();
    test_reload_and_generation();
    test_write_failure_changes_nothing();
    test_json_config();
    test_set_raw_for_state_no_setting_describes();
    test_where_the_file_is();
    test_crlf_files_stay_crlf();
}

}  // namespace tests
