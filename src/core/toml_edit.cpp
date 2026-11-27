// SPDX-License-Identifier: MIT
#include "toml_edit.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace torecomp::overlay {

namespace {

enum class Kind { Blank, Comment, Table, KeyValue, Other };

struct Parsed {
    Kind kind = Kind::Other;
    std::string name;       // table name (normalised, see norm_table), or key
    size_t value_begin = 0;  // KeyValue: first character of the value
    size_t value_end = 0;    // KeyValue: one past the last character of the value (no trailing space or comment)
};

bool is_space(char c) { return c == ' ' || c == '\t'; }

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && is_space(s[b])) ++b;
    while (e > b && is_space(s[e - 1])) --e;
    return s.substr(b, e - b);
}

// A table name as compared: `[ a . "b" ]` and `a.b` are the same table.
std::string norm_table(const std::string& name) {
    std::string out;
    for (const char c : name) {
        if (!is_space(c) && c != '"' && c != '\'') out += c;
    }
    return out;
}

// Reads a basic ("...") or literal ('...') string starting at s[i]; leaves `end` one past the closing quote.
bool read_quoted(const std::string& s, size_t i, std::string& out, size_t& end) {
    const char q = s[i];
    out.clear();
    for (++i; i < s.size(); ++i) {
        const char c = s[i];
        if (c == q) {
            end = i + 1;
            return true;
        }
        if (q == '"' && c == '\\') {
            if (++i >= s.size()) return false;
            switch (s[i]) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                default: return false;  // \u escapes and the rest: not used by these files
            }
        } else {
            out += c;
        }
    }
    return false;
}

bool plain_key(const std::string& key) {
    if (key.empty()) return false;
    for (const char c : key) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

Parsed parse_line(const std::string& line) {
    Parsed p;
    size_t i = 0;
    while (i < line.size() && is_space(line[i])) ++i;
    if (i == line.size()) {
        p.kind = Kind::Blank;
        return p;
    }
    if (line[i] == '#') {
        p.kind = Kind::Comment;
        return p;
    }
    if (line[i] == '[') {
        // An array of tables ends the previous table: its keys are nobody's here.
        const bool array = i + 1 < line.size() && line[i + 1] == '[';
        const size_t close = line.find(']', i);
        if (close == std::string::npos) return p;
        p.kind = Kind::Table;
        p.name = array ? "[[" + norm_table(line.substr(i + 2, close - i - 2)) + "]]"
                       : norm_table(line.substr(i + 1, close - i - 1));
        return p;
    }
    // key
    std::string key;
    size_t after_key = i;
    if (line[i] == '"' || line[i] == '\'') {
        if (!read_quoted(line, i, key, after_key)) return p;
    } else {
        const size_t eq = line.find('=', i);
        if (eq == std::string::npos) return p;
        key = trim(line.substr(i, eq - i));
        after_key = eq;
    }
    while (after_key < line.size() && is_space(line[after_key])) ++after_key;
    if (after_key >= line.size() || line[after_key] != '=' || key.empty()) return p;
    size_t v = after_key + 1;
    while (v < line.size() && is_space(line[v])) ++v;
    // The value ends at a comment that is outside quotes.
    size_t e = v;
    bool in_str = false;
    char quote = 0;
    for (; e < line.size(); ++e) {
        const char c = line[e];
        if (in_str) {
            if (quote == '"' && c == '\\') ++e;
            else if (c == quote) in_str = false;
        } else if (c == '"' || c == '\'') {
            in_str = true;
            quote = c;
        } else if (c == '#') {
            break;
        }
    }
    while (e > v && (is_space(line[e - 1]) || line[e - 1] == '\r')) --e;
    p.kind = Kind::KeyValue;
    p.name = std::move(key);
    p.value_begin = v;
    p.value_end = e;
    return p;
}

}  // namespace

TomlDoc::TomlDoc(const std::string& text) {
    size_t i = 0;
    while (i < text.size()) {
        const size_t nl = text.find('\n', i);
        Line l;
        if (nl == std::string::npos) {
            l.text = text.substr(i);
            i = text.size();
        } else {
            l.text = text.substr(i, nl - i);
            l.eol = "\n";
            if (!l.text.empty() && l.text.back() == '\r') {
                l.text.pop_back();
                l.eol = "\r\n";
            }
            i = nl + 1;
        }
        lines_.push_back(std::move(l));
    }
}

std::string TomlDoc::text() const {
    std::string out;
    for (const Line& l : lines_) out += l.text + l.eol;
    return out;
}

int TomlDoc::find(const std::string& table, const std::string& key) const {
    const std::string wanted = norm_table(table);
    std::string current;
    for (size_t i = 0; i < lines_.size(); ++i) {
        const Parsed p = parse_line(lines_[i].text);
        if (p.kind == Kind::Table) current = p.name;
        else if (p.kind == Kind::KeyValue && current == wanted && p.name == key) return int(i);
    }
    return -1;
}

std::optional<std::string> TomlDoc::raw(const std::string& table, const std::string& key) const {
    const int i = find(table, key);
    if (i < 0) return std::nullopt;
    const Parsed p = parse_line(lines_[size_t(i)].text);
    return lines_[size_t(i)].text.substr(p.value_begin, p.value_end - p.value_begin);
}

std::optional<bool> TomlDoc::get_bool(const std::string& table, const std::string& key) const {
    const auto r = raw(table, key);
    if (r == "true") return true;
    if (r == "false") return false;
    return std::nullopt;
}

std::optional<double> TomlDoc::get_number(const std::string& table, const std::string& key) const {
    const auto r = raw(table, key);
    if (!r || r->empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(r->c_str(), &end);
    if (*end != '\0' || !std::isfinite(v)) return std::nullopt;
    return v;
}

bool TomlDoc::unquote(const std::string& raw, std::string& out) {
    if (raw.empty() || (raw.front() != '"' && raw.front() != '\'')) return false;
    size_t end = 0;
    return read_quoted(raw, 0, out, end) && end == raw.size();
}

std::optional<std::string> TomlDoc::get_string(const std::string& table, const std::string& key) const {
    const auto r = raw(table, key);
    std::string out;
    if (!r || !unquote(*r, out)) return std::nullopt;
    return out;
}

std::optional<std::vector<std::string>> TomlDoc::get_names(const std::string& table, const std::string& key,
                                                           const std::string& separator) const {
    const auto r = raw(table, key);
    if (!r || r->empty()) return std::nullopt;
    std::vector<std::string> names;
    if (r->front() == '[') {
        size_t i = 1;
        while (true) {
            while (i < r->size() && (is_space((*r)[i]) || (*r)[i] == ',')) ++i;
            if (i >= r->size()) return std::nullopt;  // unterminated
            if ((*r)[i] == ']') return i + 1 == r->size() ? std::optional(names) : std::nullopt;
            if ((*r)[i] != '"' && (*r)[i] != '\'') return std::nullopt;
            std::string s;
            if (!read_quoted(*r, i, s, i)) return std::nullopt;
            names.push_back(std::move(s));
        }
    }
    const auto s = get_string(table, key);
    if (!s) return std::nullopt;
    if (separator.empty()) {
        if (!trim(*s).empty()) names.push_back(trim(*s));
        return names;
    }
    size_t start = 0;
    while (start <= s->size()) {
        const size_t bar = s->find(separator, start);
        const std::string name = trim(s->substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (!name.empty()) names.push_back(name);
        if (bar == std::string::npos) break;
        start = bar + separator.size();
    }
    return names;
}

int TomlDoc::insertion_point(const std::string& table) const {
    const std::string wanted = norm_table(table);
    int begin = 0;  // first line of the table's body
    if (!wanted.empty()) {
        begin = -1;
        for (size_t i = 0; i < lines_.size(); ++i) {
            const Parsed p = parse_line(lines_[i].text);
            if (p.kind == Kind::Table && p.name == wanted) {
                begin = int(i) + 1;
                break;
            }
        }
        if (begin < 0) return -1;
    }
    int end = int(lines_.size());  // one past the table's last line
    for (int i = begin; i < int(lines_.size()); ++i) {
        if (parse_line(lines_[size_t(i)].text).kind == Kind::Table) {
            end = i;
            break;
        }
    }
    int at = end;
    while (at > begin && parse_line(lines_[size_t(at - 1)].text).kind == Kind::Blank) --at;
    return at;
}

void TomlDoc::set_raw(const std::string& table, const std::string& key, const std::string& raw_value) {
    if (const int i = find(table, key); i >= 0) {
        Line& l = lines_[size_t(i)];
        const Parsed p = parse_line(l.text);
        l.text = l.text.substr(0, p.value_begin) + raw_value + l.text.substr(p.value_end);
        return;
    }
    // A key with a dot or a space must be quoted, or the file would read it as a dotted key.
    const std::string new_key = plain_key(key) ? key : quote(key);
    auto make_line = [&](const std::string& text, const std::string& eol_hint) {
        Line l;
        l.text = text;
        l.eol = eol_hint.empty() ? "\n" : eol_hint;
        return l;
    };
    int at = insertion_point(table);
    if (at >= 0) {
        std::string eol = at > 0 ? lines_[size_t(at - 1)].eol : "\n";
        if (at > 0 && lines_[size_t(at - 1)].eol.empty()) lines_[size_t(at - 1)].eol = eol = "\n";  // it was the last line
        lines_.insert(lines_.begin() + at, make_line(new_key + " = " + raw_value, eol));
        return;
    }
    // The table is missing: add it at the end, after a blank line.
    std::string eol = lines_.empty() ? "\n" : lines_.back().eol;
    if (!lines_.empty() && lines_.back().eol.empty()) lines_.back().eol = eol = "\n";
    if (!lines_.empty() && parse_line(lines_.back().text).kind != Kind::Blank) lines_.push_back(make_line("", eol));
    lines_.push_back(make_line("[" + table + "]", eol));
    lines_.push_back(make_line(new_key + " = " + raw_value, eol));
}

std::string TomlDoc::quote(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04X", static_cast<unsigned char>(c));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out + "\"";
}

std::string TomlDoc::from_number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    std::string s = buf;
    if (s.find_first_of(".eEn") == std::string::npos) s += ".0";  // a float stays a float for other readers
    return s;
}

std::string TomlDoc::from_names(const std::vector<std::string>& names, const std::string& separator) {
    std::string joined;
    for (size_t i = 0; i < names.size(); ++i) joined += (i ? separator : "") + names[i];
    return quote(joined);
}

bool read_text_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool write_text_file(const std::string& path, const std::string& text, std::string& error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target(path);
    if (target.has_parent_path()) fs::create_directories(target.parent_path(), ec);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f || !f.write(text.data(), std::streamsize(text.size()))) {
            error = "cannot write " + tmp;
            return false;
        }
    }
    fs::rename(tmp, target, ec);
    if (ec) {
        error = "cannot replace " + path + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace torecomp::overlay
