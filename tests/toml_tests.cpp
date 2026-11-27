// SPDX-License-Identifier: MIT
// The in-place TOML editor (src/core/toml_edit.h): reading, editing without touching the rest, atomic writing.
#include "test_util.h"
#include "toml_edit.h"

using namespace torecomp::overlay;

namespace tests {

static void test_reading() {
    const TomlDoc d(
        "# header\n"
        "glyphs = \"Xbox\"   # trailing comment\n"
        "key.cross = \"Z\"\n"
        "[video]\n"
        "fullscreen = true\n"
        "\"vsync\" = false\n"
        "ratio = 0.25\n"
        "weird = \"a # not a comment\"\n"
        "[keyboard]\n"
        "a = \"Return|Z\"\n"
        "b = [\"X\", \"Backspace\"]\n"
        "c = \"\"\n"
        "d = []\n"
        "e = [\"X\"\n"
        "[ a . b ]\n"
        "k = 1\n"
        "[[items]]\n"
        "z = 2\n");
    CHECK(d.get_string("", "glyphs") == "Xbox");
    CHECK(d.raw("", "key.cross") == "\"Z\"");  // a dotted key is addressed by its spelling
    CHECK(d.get_bool("video", "fullscreen") == true);
    CHECK(d.get_bool("video", "vsync") == false);  // a quoted key reads like a bare one
    CHECK(d.get_number("video", "ratio") == 0.25);
    CHECK(d.get_string("video", "weird") == "a # not a comment");
    CHECK(!d.get_bool("video", "missing") && !d.get_bool("keyboard", "fullscreen"));  // tables do not leak into each other
    CHECK(!d.get_number("", "glyphs"));  // wrong type: absent, not zero
    CHECK((d.get_names("keyboard", "a") == std::vector<std::string>{"Return", "Z"}));
    CHECK((d.get_names("keyboard", "a", ",") == std::vector<std::string>{"Return|Z"}));  // another separator
    CHECK((d.get_names("keyboard", "b") == std::vector<std::string>{"X", "Backspace"}));
    CHECK(d.get_names("keyboard", "c")->empty() && d.get_names("keyboard", "d")->empty());
    CHECK(!d.get_names("keyboard", "e"));  // unterminated array
    CHECK(d.raw("a.b", "k") == "1");        // `[ a . b ]` is the table a.b
    CHECK(!d.raw("a.b", "z") && !d.raw("items", "z"));  // keys of an array of tables are nobody's

    std::string out;
    CHECK(TomlDoc::unquote("\"a\\tb\"", out) && out == "a\tb");
    CHECK(TomlDoc::unquote("'x'", out) && out == "x");
    CHECK(!TomlDoc::unquote("x", out) && !TomlDoc::unquote("\"a\" b", out) && !TomlDoc::unquote("", out));
}

static void test_editing_keeps_the_rest() {
    const std::string original =
        "# my settings\n"
        "unknown = \"kept\"\n"
        "\n"
        "[video]\n"
        "fullscreen = false  # keep an eye on this\n"
        "future_key = 12\n"
        "\n"
        "[audio]\n"
        "volume = 1.0\n";
    TomlDoc d(original);
    d.set_raw("video", "fullscreen", "true");
    CHECK_TEXT(d.text(),
               "# my settings\nunknown = \"kept\"\n\n[video]\nfullscreen = true  # keep an eye on this\nfuture_key = 12\n\n[audio]\nvolume = 1.0\n");

    d.set_raw("video", "vsync", "false");  // a new key goes at the end of its table, before the blank line
    d.set_raw("audio", "device", TomlDoc::quote("Speakers \"A\""));
    d.set_raw("", "glyphs", TomlDoc::quote("PlayStation"));  // a top-level key goes before the first table
    d.set_raw("keyboard", "a", TomlDoc::from_names({"Return", "Z"}));  // a missing table is added at the end
    CHECK_TEXT(d.text(),
               "# my settings\nunknown = \"kept\"\nglyphs = \"PlayStation\"\n\n[video]\nfullscreen = true  # keep an eye on this\n"
               "future_key = 12\nvsync = false\n\n[audio]\nvolume = 1.0\ndevice = \"Speakers \\\"A\\\"\"\n\n[keyboard]\na = \"Return|Z\"\n");
    TomlDoc round(d.text());
    CHECK(round.get_string("audio", "device") == "Speakers \"A\"");
    CHECK((round.get_names("keyboard", "a") == std::vector<std::string>{"Return", "Z"}));

    TomlDoc empty;
    empty.set_raw("audio", "volume", TomlDoc::from_number(0.35));
    CHECK_TEXT(empty.text(), "[audio]\nvolume = 0.35\n");
    TomlDoc no_newline("[video]\nvsync = true");  // the last line has no line ending
    no_newline.set_raw("video", "fullscreen", "true");
    CHECK_TEXT(no_newline.text(), "[video]\nvsync = true\nfullscreen = true\n");
    TomlDoc crlf("[video]\r\nvsync = true\r\n");
    crlf.set_raw("video", "vsync", "false");
    crlf.set_raw("video", "fullscreen", "true");
    CHECK_TEXT(crlf.text(), "[video]\r\nvsync = false\r\nfullscreen = true\r\n");
    CHECK(TomlDoc::from_number(1.0) == "1.0" && TomlDoc::from_number(0.125) == "0.125" && TomlDoc::from_number(0.5) == "0.5");
}

static void test_tables_and_key_spelling() {
    TomlDoc nested;
    nested.set_raw("a.b", "k", "1");  // nested tables are written as dotted headers
    CHECK_TEXT(nested.text(), "[a.b]\nk = 1\n");

    TomlDoc spaced("[ video ]\nvsync = true\n");
    CHECK(spaced.raw("video", "vsync") == "true");
    spaced.set_raw("video", "fullscreen", "true");
    CHECK_TEXT(spaced.text(), "[ video ]\nvsync = true\nfullscreen = true\n");

    // A new key with a dot is quoted (a bare one would be a dotted key); one the file already spells either way is
    // edited in place, in the file's own spelling.
    TomlDoc fresh;
    fresh.set_raw("", "key.cross", "\"Z\"");
    CHECK_TEXT(fresh.text(), "\"key.cross\" = \"Z\"\n");
    TomlDoc quoted("\"key.cross\" = \"A\" # c\n");
    quoted.set_raw("", "key.cross", "\"B\"");
    CHECK_TEXT(quoted.text(), "\"key.cross\" = \"B\" # c\n");
    TomlDoc bare("key.cross = \"A\"\n");
    bare.set_raw("", "key.cross", "\"B\"");
    CHECK_TEXT(bare.text(), "key.cross = \"B\"\n");

    // A key written after an array of tables is not added to the table before it.
    TomlDoc items("[video]\nvsync = true\n[[items]]\nz = 2\n");
    items.set_raw("video", "fullscreen", "false");
    CHECK_TEXT(items.text(), "[video]\nvsync = true\nfullscreen = false\n[[items]]\nz = 2\n");
}

static void test_files() {
    TempDir dir;
    const std::string target = (dir.path / "deep" / "er" / "settings.toml").string();
    std::string error;
    CHECK(write_text_file(target, "a = 1\n", error));  // creates the folders
    CHECK(slurp(target) == "a = 1\n");
    CHECK(write_text_file(target, "a = 2\r\n", error));
    std::string back;
    CHECK(read_text_file(target, back) && back == "a = 2\r\n");  // bytes, line endings included
    CHECK(!fs::exists(target + ".tmp"));                          // the temporary file is gone
    CHECK(!read_text_file((dir.path / "missing.toml").string(), back));

    spit(dir.path / "blocker", "a file");
    error.clear();
    CHECK(!write_text_file((dir.path / "blocker" / "x.toml").string(), "a = 1\n", error) && !error.empty());
}

void run_toml_tests() {
    test_reading();
    test_editing_keeps_the_rest();
    test_tables_and_key_spelling();
    test_files();
}

}  // namespace tests
