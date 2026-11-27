// SPDX-License-Identifier: MIT
//
// A line-based reader and in-place editor for the TOML subset the settings files use: `[table]` headers (dotted for
// nested tables), `key = value` lines (bare or quoted keys), `#` comments, single-line values (booleans, numbers,
// strings, arrays of strings). Editing keeps every other line byte for byte, so a file the launcher or the player wrote
// by hand keeps its comments, order and unknown keys. Not a TOML parser: inline tables and multi-line values are left
// alone. A key is matched by its spelling: `"key.cross"` and a bare `key.cross` are the same key to this class, and a
// new key that is not plain ([A-Za-z0-9_-]) is written quoted. Ported from gcrecomp's settings editor.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace torecomp::overlay {

class TomlDoc {
public:
    TomlDoc() = default;
    explicit TomlDoc(const std::string& text);

    // The whole file again. Lines keep their original ending style (a CRLF file stays CRLF).
    std::string text() const;

    // The value as written, without the trailing comment; `table` is "" for the top level, "a.b" for [a.b].
    std::optional<std::string> raw(const std::string& table, const std::string& key) const;

    std::optional<bool> get_bool(const std::string& table, const std::string& key) const;
    std::optional<double> get_number(const std::string& table, const std::string& key) const;
    std::optional<std::string> get_string(const std::string& table, const std::string& key) const;
    // A list of names: an array of strings, or one string whose names are joined by `separator` (what the launcher
    // writes for key bindings). An empty string and `[]` give an empty list.
    std::optional<std::vector<std::string>> get_names(const std::string& table, const std::string& key,
                                                      const std::string& separator = "|") const;

    // Replaces the value of an existing key (keeping its trailing comment) or adds the key at the end of its table,
    // creating the table at the end of the file when it is missing. `raw_value` is TOML text: use the helpers below.
    void set_raw(const std::string& table, const std::string& key, const std::string& raw_value);

    static std::string quote(const std::string& s);                      // "text" with the escapes TOML needs
    static std::string from_bool(bool b) { return b ? "true" : "false"; }
    static std::string from_number(double v);                            // shortest form that keeps 4 significant digits
    static std::string from_names(const std::vector<std::string>& names, const std::string& separator = "|");  // "a|b"

    // The text of a string value (`"a\tb"` or `'a'`) decoded; false when `raw` is not a single string.
    static bool unquote(const std::string& raw, std::string& out);

private:
    struct Line {
        std::string text;  // without the line ending
        std::string eol;   // "\n", "\r\n" or "" (last line)
    };
    // Index of the line holding `key` inside `table`, or -1.
    int find(const std::string& table, const std::string& key) const;
    // Where a new key of `table` goes (line index), or -1 when the table does not exist.
    int insertion_point(const std::string& table) const;

    std::vector<Line> lines_;
};

// Reads a whole file; false when it cannot be opened (a missing file included).
bool read_text_file(const std::string& path, std::string& out);
// Writes `path` through a temporary file next to it and a rename (creating the folder), so that a reader (the
// launcher) never sees half a file. False with `error` on failure.
bool write_text_file(const std::string& path, const std::string& text, std::string& error);

}  // namespace torecomp::overlay
