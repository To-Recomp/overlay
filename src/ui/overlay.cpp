// SPDX-License-Identifier: MIT
// The in-game settings overlay: Dear ImGui over the program's window and OpenGL context (see
// include/torecomp/overlay/overlay.h). Its pages and rows come from the game's manifest; what the program has to do
// itself (devices, key capture, applying files) goes through Host.
//
// Input: while the overlay is open every keyboard / mouse / gamepad event is consumed (process_event returns true) and
// the host is told to hand the game a controller at rest (Host::set_suspended). The gamepad is read by ImGui's SDL3
// backend itself (ImGui_ImplSDL3_GamepadMode_AutoAll: it opens its own SDL_Gamepad handles, which SDL allows next to
// the ones the program owns) and drives the navigation only while the panel is open and no rebinding capture runs;
// the host stays the single owner of the pads for the game and for captures.
//
// The overlay keeps no setting of its own: every change is one Instance call (the file is edited in place) followed
// by Host::changed. There is one overlay per process, because ImGui's context is global.
#include "torecomp/overlay/overlay.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <system_error>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include "imgui_internal.h"  // the key ownership calls and the current window's text baseline
#include "theme.h"

namespace torecomp::overlay {
namespace {

// ---------------------------------------------------------------------------------------------------------------
// Text. Every string of the overlay's own is here, so a translation only has to replace this block (the font, Cabin,
// covers the Latin alphabets). Everything else the player reads comes from the manifest.
// ---------------------------------------------------------------------------------------------------------------
namespace kText {
const char* const title = "Settings";
const char* const help_page = "Help";
const char* const quit_page = "Quit";

const char* const on = "On";
const char* const off = "Off";
const char* const unavailable = " (unavailable)";

const char* const primary = "Primary";
const char* const secondary = "Secondary";
const char* const column[] = {"Third", "Fourth"};
const char* const none_bound = "-";
const char* const press_key = "Press a key...";
const char* const press_pad_chip = "Press...";
const char* const press_pad = "Press a button or move a stick...";
const char* const press_hint = "Esc cancels; it also gives up after 5 seconds.";
const char* const no_host = "This program cannot read keys and buttons for rebinding.";
const char* const clear = "Clear";
const char* const defaults_row = "Defaults";
const char* const restore = "Restore defaults";
const char* const restore_confirm = "Click again to restore";

const char* const quit_row = "Exit";
const char* const quit_button = "Quit the game";
const char* const quit_confirm = "Click again to quit";
const char* const quit_note = "Ends the game. Your settings are already saved.";

const char* const help_open = "F1 or the gamepad's Guide button (or Back + Start) opens and closes this panel.";
const char* const help_nav = "Up / Down (D-pad or left stick) pick a line, Left / Right change it, Enter or A act on it.";
const char* const help_close = "Esc or B closes the panel.";
const char* const help_pages = "Page Up / Page Down or LB / RB switch pages.";
const char* const help_saved = "Settings are saved as soon as you change them.";
const char* const help_files = "They live in these files, which the launcher edits too:";
const char* const help_no_files = "No configuration file is declared: nothing is saved.";
const char* const save_failed = "The change could not be saved.";
}  // namespace kText

// ---------------------------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------------------------
constexpr float kBaseFontSize = 19.0f;      // at kReferenceHeight
constexpr float kReferenceHeight = 720.0f;  // window height where the interface is drawn at 1x
constexpr double kCaptureTimeout = 5.0;
constexpr double kListRefresh = 2.0;
constexpr double kConfirmWindow = 4.0;
constexpr double kSliderCommitInterval = 0.1;  // a dragged slider writes the file at most this often
constexpr ImGuiID kNavOwner = 0x0E57;

struct Page {
    enum Kind { Settings, Help, Quit } kind = Settings;
    std::string name;
    std::vector<int> settings;  // indices into manifest().settings, in manifest order
};

struct Capture {
    bool active = false;
    bool pad = false;
    int setting = -1;
    int action = 0;
    int slot = 0;
    int page = -1;
    double started = 0.0;
};

struct Pending {  // a slider being dragged: committed at most every kSliderCommitInterval
    int setting = -1;
    double value = 0.0;
    double committed_at = 0.0;
};

struct State {
    SDL_Window* window = nullptr;
    Host* host = nullptr;
    std::unique_ptr<Instance> instance;
    std::vector<std::string> help_files;  // the configuration files' paths, shown on the Help page

    bool inited = false;
    bool visible = false;
    bool just_opened = false;
    bool quit = false;
    bool cursor_was_visible = true;

    std::unique_ptr<ImGuiStyle> base_style;  // unscaled; the live style is rebuilt from it when the scale changes
    float scale = 0.0f;

    // What the files say, read again only when Instance::generation() changes.
    uint64_t cache_generation = ~uint64_t{0};
    std::vector<Value> values;
    std::vector<char> enabled;
    std::string glyphs = "GameCube";  // input/glyphs: which controller's button names to show
    bool stats_on = false;            // video/stats == "fps"

    std::vector<Page> pages;
    int page = 0;
    int goto_page = -1;
    int last_page = -1;
    std::string error;
    Capture cap;

    std::map<std::string, std::vector<std::string>> lists;  // Host::list results, refreshed every kListRefresh seconds
    double lists_at = -1e9;
    bool pad_first = false;  // a pad was connected when the panel opened: its bindings come first
    bool pad_hold = false;   // a pad capture ended: navigation waits until the pad's buttons are released

    int armed_key = -2;  // the "click again" button that was clicked once (-1: quit, else a setting index)
    double armed_until = 0.0;
    Pending pending;

    char text_buf[260] = {};

    // Console-style navigation: one row has the focus; Up / Down move it, Left / Right change its value, A / Enter act.
    int nav_row = 0;
    int nav_col = 0;          // the chip of a binding row (the last one is Clear)
    int nav_page = -1;        // the page the focus belongs to
    int row_counter = 0;      // rows drawn so far this frame
    int row_count_prev = 0;   // rows of the page last frame
    int nav_adjust = 0;       // -1 / +1: Left / Right pressed this frame, until a row takes it
    bool nav_activate = false;
    bool scroll_pending = false;  // keep the focused row in view
    int scroll_delta = 0;         // pages without rows: Up / Down scroll
    std::string help_now, help_prev;  // the help of the focused row, shown in the bottom bar (one frame late)
};

State g;

const Setting& setting(int i) { return g.instance->manifest().settings[static_cast<size_t>(i)]; }

// ---------------------------------------------------------------------------------------------------------------
// Look
// ---------------------------------------------------------------------------------------------------------------
ImVec4 accent() { return theme::highlight(); }
ImVec4 error_color() { return theme::error(); }
using theme::with_alpha;

// The interface follows the window height: 1x at 720 px, 0.75x..3x. The style is rebuilt from the unscaled copy so
// repeated resizes never accumulate rounding; the font atlas is not touched (ImGui 1.92 rasterizes fonts at the
// size asked for, through style.FontScaleMain).
void apply_scale(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = *g.base_style;
    st.ScaleAllSizes(scale);
    st.FontSizeBase = kBaseFontSize;
    st.FontScaleMain = scale;
    g.scale = scale;
}

// ---------------------------------------------------------------------------------------------------------------
// Values and writes
// ---------------------------------------------------------------------------------------------------------------
// The text of a TOML string without its quotes.
std::string unquote(const std::string& s) {
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) return s.substr(1, s.size() - 2);
    return s;
}

void refresh_cache() {
    const uint64_t generation = g.instance->generation();
    const size_t count = g.instance->manifest().settings.size();
    if (generation == g.cache_generation && g.values.size() == count) return;
    g.cache_generation = generation;
    g.values.resize(count);
    g.enabled.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const Setting& s = setting(static_cast<int>(i));
        g.values[i] = g.instance->read(s);
        g.enabled[i] = g.instance->enabled(s) ? 1 : 0;
    }
    const std::optional<std::string> glyphs = g.instance->raw("input", "glyphs");
    g.glyphs = glyphs ? unquote(*glyphs) : "GameCube";
    const std::optional<std::string> stats = g.instance->raw("main", "video/stats");
    g.stats_on = stats && unquote(*stats) == "fps";
}

// A write went through (or not): the program re-reads its files, or the player sees why not.
void written(const Setting& s, bool ok, const std::string& error) {
    if (ok) {
        g.error.clear();
        if (g.host) g.host->changed(s);
    } else {
        g.error = error.empty() ? kText::save_failed : error;
    }
}

void write_choice(const Setting& s, int choice) {
    std::string err;
    const bool ok = g.instance->select(s, choice, err);
    written(s, ok, err);
}

void write_dynamic(const Setting& s, const std::string& item) {
    std::string err;
    const bool ok = g.instance->select_dynamic(s, item, err);
    written(s, ok, err);
}

void write_number(const Setting& s, double value) {
    std::string err;
    const bool ok = g.instance->set_number(s, value, err);
    written(s, ok, err);
}

void write_text(const Setting& s, const std::string& value) {
    std::string err;
    const bool ok = g.instance->set_text(s, value, err);
    written(s, ok, err);
}

void write_keys(const Setting& s, const BindingAction& action, const std::vector<std::string>& names) {
    std::string err;
    const bool ok = g.instance->set_keys(s, action, names, err);
    written(s, ok, err);
}

void flush_pending() {
    if (g.pending.setting >= 0) write_number(setting(g.pending.setting), g.pending.value);
    g.pending = Pending{};
}

// The items a Dynamic setting offers, asked of the host at most every kListRefresh seconds.
const std::vector<std::string>& dynamic_items(const std::string& list) {
    auto it = g.lists.find(list);
    if (it == g.lists.end()) it = g.lists.emplace(list, g.host ? g.host->list(list) : std::vector<std::string>{}).first;
    return it->second;
}

// ---------------------------------------------------------------------------------------------------------------
// Console-style navigation. A page is a list of rows; exactly one has the focus. A row takes the Left / Right and A
// presses of the frame when it has the focus (and is not greyed out).
// ---------------------------------------------------------------------------------------------------------------
struct RowState {
    bool open = false;
    bool enabled = true;
    float top = 0.0f;
    int index = -1;
} g_row;

bool row_focused() { return g_row.open && g_row.index == g.nav_row; }

bool take_adjust(int& dir) {
    if (!row_focused() || !g_row.enabled || g.nav_adjust == 0) return false;
    dir = g.nav_adjust;
    g.nav_adjust = 0;
    return true;
}

bool take_activate() {
    if (!row_focused() || !g_row.enabled || !g.nav_activate) return false;
    g.nav_activate = false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Layout helpers
// ---------------------------------------------------------------------------------------------------------------
// A row is a label at the left and a control at the right, closed by a fine line. The focused row (Up / Down, or the
// mouse passing over it) is the lighter one with the feather in the margin, as in the series' option screens.
void row_close() {
    if (!g_row.open) return;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float x0 = ImGui::GetWindowPos().x, x1 = x0 + ImGui::GetWindowWidth();
    const float top = g_row.top, bottom = ImGui::GetCursorScreenPos().y - st.ItemSpacing.y * 0.5f;
    const ImGuiIO& io = ImGui::GetIO();
    // The mouse moves the focus onto the row it passes over (not while it rests, so the pad keeps it).
    if ((io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        io.MousePos.x >= x0 && io.MousePos.x < x1 && io.MousePos.y >= top && io.MousePos.y < bottom)
        g.nav_row = g_row.index;
    const bool hot = g_row.index == g.nav_row;
    g_row.open = false;
    // The look decides how a row is closed: its line, and for the focused one its band and cursor (in the margin,
    // outside the child's clip rectangle, so on the foreground list).
    theme::draw_row(dl, ImGui::GetForegroundDrawList(), x0, top, x1, bottom, hot, ImGui::GetFontSize() / 17.0f);
}

void row_label(const std::string& text, const std::string& help = {}, bool enabled = true) {
    row_close();
    g_row.open = true;
    g_row.enabled = enabled;
    g_row.index = g.row_counter++;
    g_row.top = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y * 0.5f;
    if (g_row.index == g.nav_row) g.help_now = help;
    ImGui::AlignTextToFramePadding();
    const float inset = ImGui::GetFontSize() * 1.1f;  // the label does not touch the edge of the bar
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + inset);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float shadow = ImGui::GetFontSize() * 0.07f;
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + shadow, at.y + shadow + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset),
                                        IM_COL32(0, 0, 20, static_cast<int>(190.0f * ImGui::GetStyle().Alpha)), text.c_str());
    ImGui::TextUnformatted(text.c_str());
    if (g.scroll_pending && g_row.index == g.nav_row) {  // the focus moved: bring the row into view
        ImGui::SetScrollHereY(0.5f);
        g.scroll_pending = false;
    }
    ImGui::SameLine(ImGui::GetFontSize() * 12.0f + inset);
}

// A small heading over a group of rows: spaced dim capitals, not focusable.
void group_heading(const std::string& text) {
    row_close();
    const float fs = ImGui::GetFontSize();
    ImGui::Dummy(ImVec2(0.0f, fs * 0.35f));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + fs * 1.1f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    float x = at.x;
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const size_t len = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;  // keep a UTF-8 sequence whole
        char one[5] = {};
        std::memcpy(one, text.data() + i, std::min(len, text.size() - i));
        if (lead < 0x80 && lead >= 'a' && lead <= 'z') one[0] = static_cast<char>(lead - 'a' + 'A');
        dl->AddText(ImVec2(x, at.y), color, one);
        x += ImGui::CalcTextSize(one).x + fs * (lead == ' ' ? 0.35f : 0.16f);
        i += len;
    }
    ImGui::Dummy(ImVec2(x - at.x, ImGui::GetTextLineHeight()));
}

int step_index(int index, int dir, int count) {
    if (index < 0) return dir > 0 ? 0 : count - 1;
    return (index + count + dir) % count;
}

// The labels side by side ("On Off"): the current one lit, the others dim; a click picks one, Left / Right move
// (wrapping), A moves forward. `flip` shows a two-label pair "Off, On" as "On Off", the way the series draws it.
// True when the index changed.
bool segmented(const char* id, int& index, const std::vector<std::string>& labels, bool flip) {
    const int count = static_cast<int>(labels.size());
    bool changed = false;
    int dir = 0;
    if (take_adjust(dir)) {
        index = step_index(index, dir, count);
        changed = true;
    } else if (take_activate()) {
        index = step_index(index, 1, count);
        changed = true;
    }
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    const float pad = ImGui::GetFontSize() * 1.2f;
    for (int k = 0; k < count; ++k) {
        const int i = flip ? count - 1 - k : k;
        const char* label = labels[static_cast<size_t>(i)].c_str();
        const bool lit = index == i;
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_Text, lit ? theme::highlight() : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::Selectable(label, false, ImGuiSelectableFlags_None, ImVec2(ImGui::CalcTextSize(label).x + pad, 0.0f)) && !lit) {
            index = i;
            changed = true;
        }
        ImGui::PopStyleColor();
        ImGui::PopID();
        if (k + 1 < count) ImGui::SameLine();
    }
    ImGui::PopStyleColor();
    ImGui::PopID();
    return changed;
}

// "< value >": the arrows step through the items (wrapping), a click on the value steps forward. `index` -1 shows "-".
// True on a change.
bool arrow_choice(const char* id, int& index, const std::vector<std::string>& items) {
    const int count = static_cast<int>(items.size());
    if (count == 0) return false;
    const float fs = ImGui::GetFontSize();
    float width = fs * 8.0f;
    for (const std::string& item : items) width = std::max(width, ImGui::CalcTextSize(item.c_str()).x + fs * 1.5f);
    width = std::min(width, fs * 24.0f);
    bool changed = false;
    int dir = 0;
    if (take_adjust(dir)) {
        index = step_index(index, dir, count);
        changed = true;
    } else if (take_activate()) {
        index = step_index(index, 1, count);
        changed = true;
    }
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    if (ImGui::ArrowButton("##prev", ImGuiDir_Left)) {
        index = step_index(index, -1, count);
        changed = true;
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, theme::highlight());
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.0f));
    const char* shown = index >= 0 ? items[static_cast<size_t>(index)].c_str() : kText::none_bound;
    if (ImGui::Selectable(shown, false, ImGuiSelectableFlags_None, ImVec2(width, 0.0f))) {
        index = step_index(index, 1, count);
        changed = true;
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::ArrowButton("##next", ImGuiDir_Right)) {
        index = step_index(index, 1, count);
        changed = true;
    }
    ImGui::PopStyleColor();
    ImGui::PopID();
    return changed;
}

void error_text(const std::string& message) {
    ImGui::PushStyleColor(ImGuiCol_Text, error_color());
    ImGui::TextWrapped("%s", message.c_str());
    ImGui::PopStyleColor();
}

// "Click again" buttons: the first click arms for kConfirmWindow seconds, the second one inside it acts.
bool confirm_button(int key, const char* label, const char* confirm_label, float width = 0.0f) {
    const double now = ImGui::GetTime();
    const bool armed = g.armed_key == key && now < g.armed_until;
    if (armed) ImGui::PushStyleColor(ImGuiCol_Button, with_alpha(error_color(), 0.55f));
    bool clicked = ImGui::Button(armed ? confirm_label : label, ImVec2(width, 0.0f));
    clicked = take_activate() || clicked;
    if (armed) ImGui::PopStyleColor();
    if (!clicked) return false;
    if (armed) {
        g.armed_until = 0.0;
        return true;
    }
    g.armed_key = key;
    g.armed_until = now + kConfirmWindow;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
// Pad button names: the file always holds the Xbox vocabulary; the `input/glyphs` value only changes what is shown.
// ---------------------------------------------------------------------------------------------------------------
struct PadNames {
    const char* xbox;
    const char* nintendo;
    const char* playstation;
};
constexpr PadNames kPadNames[] = {
    {"A", "B", "Cross"},     {"B", "A", "Circle"},    {"X", "Y", "Square"},    {"Y", "X", "Triangle"},
    {"LB", "L", "L1"},       {"RB", "R", "R1"},       {"LT", "ZL", "L2"},      {"RT", "ZR", "R2"},
    {"Back", "-", "Create"}, {"Start", "+", "Options"},
};

std::string pad_display_name(const std::string& name, const std::string& family) {
    std::string n = name;
    // The launcher's alternative spellings of the face buttons.
    if (n == "Cross") n = "A";
    else if (n == "Circle") n = "B";
    else if (n == "Square") n = "X";
    else if (n == "Triangle") n = "Y";
    for (const PadNames& p : kPadNames) {
        if (n != p.xbox) continue;
        if (family == "Nintendo") return p.nintendo;
        if (family == "PlayStation") return p.playstation;
        return p.xbox;  // GameCube and Xbox show the Xbox positions
    }
    return n;
}

// ---------------------------------------------------------------------------------------------------------------
// Rebinding
// ---------------------------------------------------------------------------------------------------------------
void cancel_capture() {
    if (!g.cap.active) return;
    if (g.host) g.host->cancel_capture();
    if (g.cap.pad) g.pad_hold = true;
    g.cap.active = false;
}

void start_capture(int setting_index, int action, int slot, bool pad) {
    if (!g.host) {
        g.error = kText::no_host;
        return;
    }
    cancel_capture();
    g.host->begin_capture(pad);
    g.cap = Capture{true, pad, setting_index, action, slot, g.page, ImGui::GetTime()};
    g.error.clear();
}

// The new name replaces the chip that was clicked (or fills the empty one); the same name elsewhere in the action is
// dropped.
void finish_capture(const std::string& name) {
    const Setting& s = setting(g.cap.setting);
    const BindingAction& action = s.bindings.actions[static_cast<size_t>(g.cap.action)];
    std::vector<std::string> names = g.instance->keys(s, action);
    const size_t pos = std::min(static_cast<size_t>(g.cap.slot), names.size());
    if (pos < names.size())
        names[pos] = name;
    else
        names.push_back(name);
    for (size_t i = names.size(); i-- > 0;)
        if (i != pos && names[i] == name) names.erase(names.begin() + static_cast<std::ptrdiff_t>(i));
    // The button that ended a pad capture is still down: it must not also act on the focused chip.
    if (g.cap.pad) g.pad_hold = true;
    g.cap.active = false;
    write_keys(s, action, names);
}

// Called once per frame while the panel is open, before any widget.
void poll_capture() {
    if (!g.cap.active) return;
    std::string name;
    if (g.host && g.host->poll_capture(name)) {
        finish_capture(name);
    } else if (!g.host || !g.host->capturing()) {
        g.cap.active = false;  // ended elsewhere
    } else if (ImGui::GetTime() - g.cap.started > kCaptureTimeout) {
        cancel_capture();
    }
}

void binding_chip(int setting_index, int action, int slot, bool pad, const std::vector<std::string>& names, float width, bool focused) {
    const bool waiting = g.cap.active && g.cap.setting == setting_index && g.cap.action == action && g.cap.slot == slot;
    std::string text;
    if (waiting)
        text = pad ? kText::press_pad_chip : kText::press_key;
    else if (static_cast<size_t>(slot) < names.size())
        text = pad ? pad_display_name(names[static_cast<size_t>(slot)], g.glyphs) : names[static_cast<size_t>(slot)];
    else
        text = kText::none_bound;
    ImGui::PushID(slot);
    if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, with_alpha(accent(), 0.80f));
    if (ImGui::Button(text.c_str(), ImVec2(width, 0.0f))) start_capture(setting_index, action, slot, pad);
    if (waiting) ImGui::PopStyleColor();
    if (focused)  // the pad's cursor is on this chip
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::ColorConvertFloat4ToU32(accent()), 0.0f, 0, 2.0f);
    ImGui::PopID();
}

std::string column_title(int slot) {
    if (slot == 0) return kText::primary;
    if (slot == 1) return kText::secondary;
    if (slot - 2 < static_cast<int>(sizeof(kText::column) / sizeof(kText::column[0]))) return kText::column[slot - 2];
    return "#" + std::to_string(slot + 1);
}

// The file's own spelling of a default, back to the launcher's names: "Left Shift" -> "Shift".
std::vector<std::string> default_names(const Setting& s, const std::string& text) {
    std::vector<std::string> out;
    const std::string joined = unquote(text);
    const std::string& sep = s.bindings.separator.empty() ? std::string("|") : s.bindings.separator;
    size_t from = 0;
    while (from <= joined.size() && !joined.empty()) {
        size_t to = joined.find(sep, from);
        if (to == std::string::npos) to = joined.size();
        std::string name = joined.substr(from, to - from);
        for (const auto& [launcher, file] : s.bindings.names)
            if (file == name) {
                name = launcher;
                break;
            }
        if (!name.empty()) out.push_back(name);
        from = to + sep.size();
    }
    return out;
}

bool has_defaults(const Setting& s) {
    for (const BindingAction& a : s.bindings.actions)
        if (s.defaults.count(a.key)) return true;
    return false;
}

// One row per action: the name, `max` chips and a Clear button. On the focused row Left / Right move between the chips
// and Clear, A rebinds the chip or clears the action.
void draw_bindings(int idx, const Setting& s, bool on) {
    const float fs = ImGui::GetFontSize();
    const int max = std::max(1, s.bindings.max);
    const bool pad = !s.bindings.actions.empty() && s.bindings.actions.front().pad;
    const float inset = fs * 1.1f, clear_w = fs * 4.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    // The chips shrink when there are many, to stay inside the panel (label column, chips, Clear, scrollbar).
    const float room = ImGui::GetWindowWidth() - (fs * 12.0f + inset) - clear_w - fs * 3.0f - spacing * float(max + 1);
    const float chip_w = std::clamp(room / float(max), fs * 3.0f, fs * 8.5f);

    // The column titles, over the chips (same offsets as the rows' chips: label inset, then 12 em, then a chip and a gap).
    row_close();
    {
        const float x1 = fs * 12.0f + inset;
        for (int slot = 0; slot < max; ++slot) {
            const std::string title = column_title(slot);
            const float x = x1 + float(slot) * (chip_w + spacing) + (chip_w - ImGui::CalcTextSize(title.c_str()).x) * 0.5f;
            if (slot == 0)
                ImGui::SetCursorPosX(x);
            else
                ImGui::SameLine(x);
            ImGui::TextDisabled("%s", title.c_str());
        }
    }
    for (size_t a = 0; a < s.bindings.actions.size(); ++a) {
        const BindingAction& action = s.bindings.actions[a];
        const std::vector<std::string> names = g.instance->keys(s, action);
        row_label(action.label, s.help, on);
        const bool here = row_focused();
        int dir = 0;
        if (here && take_adjust(dir)) g.nav_col = std::clamp(g.nav_col + dir, 0, max);
        const bool act = here && take_activate();
        ImGui::PushID(static_cast<int>(a));
        for (int slot = 0; slot < max; ++slot) {
            binding_chip(idx, static_cast<int>(a), slot, action.pad, names, chip_w, here && g.nav_col == slot);
            ImGui::SameLine();
        }
        ImGui::BeginDisabled(names.empty());
        const bool clear = ImGui::Button(kText::clear, ImVec2(clear_w, 0.0f));
        if (here && g.nav_col == max)
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::ColorConvertFloat4ToU32(accent()), 0.0f, 0, 2.0f);
        ImGui::EndDisabled();
        if (static_cast<int>(names.size()) > max) {
            ImGui::SameLine();
            ImGui::TextDisabled("(+%d)", static_cast<int>(names.size()) - max);
        }
        ImGui::PopID();
        if (act && g.nav_col < max) start_capture(idx, static_cast<int>(a), g.nav_col, action.pad);
        if (clear || (act && g.nav_col == max && !names.empty())) {
            if (g.cap.active) cancel_capture();
            write_keys(s, action, {});
        }
    }

    row_close();
    if (g.cap.active && g.cap.setting == idx) {
        ImGui::TextColored(accent(), "%s", pad ? kText::press_pad : kText::press_key);
        ImGui::SameLine();
        ImGui::TextDisabled("%s", kText::press_hint);
    }
    if (has_defaults(s)) {
        row_label(kText::defaults_row, s.help, on);
        if (confirm_button(idx, kText::restore, kText::restore_confirm, fs * 11.0f)) {
            if (g.cap.active) cancel_capture();
            for (const BindingAction& action : s.bindings.actions) {
                const auto it = s.defaults.find(action.key);
                if (it != s.defaults.end()) write_keys(s, action, default_names(s, it->second));
                if (!g.error.empty()) break;
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Rows of a setting
// ---------------------------------------------------------------------------------------------------------------
struct NumberFormat {
    std::string imgui;  // the printf format ImGui draws the value with
    int decimals;       // the decimals kept when writing (-1: all)
};

NumberFormat number_format(const std::string& f) {
    if (f == "%d") return {"%.0f", 0};
    if (f.size() >= 4 && f.compare(0, 2, "%.") == 0 && f.back() == 'f') return {f, std::atoi(f.c_str() + 2)};
    return {"%g", -1};
}

double round_to(double v, int decimals) {
    if (decimals < 0) return v;
    const double p = std::pow(10.0, decimals);
    return std::round(v * p) / p;
}

// The approved slider: while it is dragged the value is held in `g.pending` and written every kSliderCommitInterval
// and when the drag ends, so a drag does not rewrite the file on every frame. Left / Right on the focused row move it
// by `step`.
void draw_slider(int idx, const Setting& s, const Value& v) {
    const Slider& sl = s.slider;
    const NumberFormat fmt = number_format(sl.format);
    double value = g.pending.setting == idx ? g.pending.value : (v.known ? v.number : sl.min);
    int dir = 0;
    if (take_adjust(dir)) {
        value = round_to(std::clamp(value + static_cast<double>(dir) * sl.step, sl.min, sl.max), fmt.decimals);
        g.pending.setting = idx;
        g.pending.value = value;
    }
    float shown = static_cast<float>(value);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::SliderFloat("##slider", &shown, static_cast<float>(sl.min), static_cast<float>(sl.max), fmt.imgui.c_str(),
                           ImGuiSliderFlags_AlwaysClamp)) {
        g.pending.setting = idx;
        g.pending.value = round_to(static_cast<double>(shown), fmt.decimals);
    }
    if (g.pending.setting == idx && (!ImGui::IsItemActive() || ImGui::GetTime() - g.pending.committed_at > kSliderCommitInterval)) {
        write_number(s, g.pending.value);
        g.pending = Pending{};
        g.pending.committed_at = ImGui::GetTime();
    }
}

// A text field: the mouse and keyboard edit it (Enter or leaving the field writes); with a pad it is read-only. Enter
// on the focused row goes into the field.
void draw_text(int idx, const Setting& s, const Value& v) {
    const bool pad = g.pad_first;  // with a pad the field is read-only: there is no keyboard to type on
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20.0f);
    ImGui::PushID(idx);
    if (ImGui::GetActiveID() != ImGui::GetID("##text")) {  // not being edited: show what the file says
        std::snprintf(g.text_buf, sizeof(g.text_buf), "%s", v.text.c_str());
    }
    if (take_activate() && !pad) ImGui::SetKeyboardFocusHere();
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
    if (pad) flags |= ImGuiInputTextFlags_ReadOnly;
    bool commit = ImGui::InputText("##text", g.text_buf, sizeof(g.text_buf), flags);
    commit = ImGui::IsItemDeactivatedAfterEdit() || commit;
    ImGui::PopID();
    if (commit && !pad && v.text != g.text_buf) write_text(s, g.text_buf);
}

void draw_choices(const Setting& s, const Value& v) {
    if (s.dynamic) {
        // [empty_label] + the host's list; a stored name that is not listed stays at the end and changes nothing.
        const std::vector<std::string>& listed = dynamic_items(s.dynamic->list);
        std::vector<std::string> items{s.dynamic->empty_label};
        items.insert(items.end(), listed.begin(), listed.end());
        int index = 0;
        if (!v.dynamic.empty()) {
            const auto it = std::find(listed.begin(), listed.end(), v.dynamic);
            if (it != listed.end()) {
                index = static_cast<int>(it - listed.begin()) + 1;
            } else {
                items.push_back(v.dynamic + kText::unavailable);
                index = static_cast<int>(items.size()) - 1;
            }
        }
        const int before = index;
        if (arrow_choice("##dynamic", index, items) && index != before) {
            if (index == 0)
                write_dynamic(s, "");
            else if (static_cast<size_t>(index) <= listed.size())
                write_dynamic(s, listed[static_cast<size_t>(index) - 1]);
        }
        return;
    }
    if (s.choices.empty()) return;
    std::vector<std::string> labels;
    for (const Choice& c : s.choices) labels.push_back(c.label);
    int index = v.choice;
    bool changed = false;
    if (s.style == ChoiceStyle::Dropdown) {
        changed = arrow_choice("##choice", index, labels);
    } else {
        bool flip = false;
        if (s.style == ChoiceStyle::Toggle && labels.size() == 2) {
            std::string first = labels[0];
            std::transform(first.begin(), first.end(), first.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            flip = first == "off" || first == "no" || first == "disabled" || first == "false";
        }
        changed = segmented("##choice", index, labels, flip);
    }
    if (changed && index != v.choice) write_choice(s, index);
}

void draw_setting(int idx) {
    const Setting& s = setting(idx);
    const Value& v = g.values[static_cast<size_t>(idx)];
    const bool on = g.enabled[static_cast<size_t>(idx)] != 0;
    ImGui::PushID(idx);
    if (!on) ImGui::BeginDisabled();
    switch (s.kind) {
        case ControlKind::Choices:
            row_label(s.label, s.help, on);
            draw_choices(s, v);
            break;
        case ControlKind::Slider:
            row_label(s.label, s.help, on);
            draw_slider(idx, s, v);
            break;
        case ControlKind::Text:
            row_label(s.label, s.help, on);
            draw_text(idx, s, v);
            break;
        case ControlKind::Bindings:
            draw_bindings(idx, s, on);
            break;
    }
    if (!on) ImGui::EndDisabled();
    ImGui::PopID();
}

// ---------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------
void page_settings(Page& page) {
    // A pad is connected: its bindings come before the keyboard's (the Bindings settings swap places among themselves).
    std::vector<int> order = page.settings;
    if (g.pad_first) {
        std::vector<size_t> slots;
        std::vector<int> bindings;
        for (size_t i = 0; i < order.size(); ++i)
            if (setting(order[i]).kind == ControlKind::Bindings) {
                slots.push_back(i);
                bindings.push_back(order[i]);
            }
        const auto is_pad = [](int i) {
            const Setting& s = setting(i);
            return !s.bindings.actions.empty() && s.bindings.actions.front().pad;
        };
        std::stable_partition(bindings.begin(), bindings.end(), is_pad);
        for (size_t k = 0; k < slots.size(); ++k) order[slots[k]] = bindings[k];
    }
    std::string group;
    for (const int idx : order) {
        const Setting& s = setting(idx);
        if (!s.group.empty() && s.group != group) group_heading(s.group);
        group = s.group;
        draw_setting(idx);
    }
}

void page_help() {
    if (g.scroll_delta != 0) ImGui::SetScrollY(ImGui::GetScrollY() + static_cast<float>(g.scroll_delta) * ImGui::GetFontSize() * 3.0f);
    for (const char* line : {kText::help_open, kText::help_nav, kText::help_close, kText::help_pages}) {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", line);
    }
    ImGui::Spacing();
    ImGui::TextWrapped("%s", kText::help_saved);
    ImGui::Spacing();
    if (g.help_files.empty()) {
        ImGui::TextDisabled("%s", kText::help_no_files);
        return;
    }
    ImGui::TextWrapped("%s", kText::help_files);
    for (const std::string& path : g.help_files) {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", path.c_str());
    }
}

void page_quit() {
    ImGui::TextWrapped("%s", kText::quit_note);
    ImGui::Spacing();
    row_label(kText::quit_row);
    if (confirm_button(-1, kText::quit_button, kText::quit_confirm, ImGui::GetFontSize() * 12.0f)) {
        if (g.host) g.host->quit();
        g.quit = true;
    }
}

// The keys that move the focus are taken for the overlay (the toolkit's own navigation would move through every widget,
// the arrow buttons included): Up / Down go from row to row, Left / Right change the value, A / Enter / Space act.
// Pad: D-pad or left stick, A. They repeat while held. While a text field is edited the keys are its own.
void read_nav_input() {
    g.nav_adjust = 0;
    g.nav_activate = false;
    g.scroll_delta = 0;
    if (g.cap.active || g.pad_hold || ImGui::GetIO().WantTextInput) return;  // the next key or button belongs to the capture / the field; or to a pad button still held
    constexpr ImGuiKey kKeys[] = {ImGuiKey_UpArrow,        ImGuiKey_DownArrow,        ImGuiKey_LeftArrow,        ImGuiKey_RightArrow,
                                  ImGuiKey_Enter,          ImGuiKey_KeypadEnter,      ImGuiKey_Space,            ImGuiKey_GamepadDpadUp,
                                  ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickUp,
                                  ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_GamepadFaceDown};
    for (const ImGuiKey k : kKeys) ImGui::SetKeyOwner(k, kNavOwner, ImGuiInputFlags_LockThisFrame);
    auto repeat = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, kNavOwner); };
    auto once = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kNavOwner); };
    const bool up = repeat(ImGuiKey_UpArrow) || repeat(ImGuiKey_GamepadDpadUp) || repeat(ImGuiKey_GamepadLStickUp);
    const bool down = repeat(ImGuiKey_DownArrow) || repeat(ImGuiKey_GamepadDpadDown) || repeat(ImGuiKey_GamepadLStickDown);
    const bool left = repeat(ImGuiKey_LeftArrow) || repeat(ImGuiKey_GamepadDpadLeft) || repeat(ImGuiKey_GamepadLStickLeft);
    const bool right = repeat(ImGuiKey_RightArrow) || repeat(ImGuiKey_GamepadDpadRight) || repeat(ImGuiKey_GamepadLStickRight);
    const int rows = g.row_count_prev;
    if (rows > 0) {
        if (up != down) {
            g.nav_row = (g.nav_row + rows + (down ? 1 : -1)) % rows;  // past the last row comes the first
            g.scroll_pending = true;
        }
    } else {
        g.scroll_delta = (down ? 1 : 0) - (up ? 1 : 0);  // a page without rows scrolls
    }
    if (left != right) g.nav_adjust = right ? 1 : -1;
    g.nav_activate = once(ImGuiKey_Enter) || once(ImGuiKey_KeypadEnter) || once(ImGuiKey_Space) || once(ImGuiKey_GamepadFaceDown);
}

void draw_page(int index) {
    Page& page = g.pages[static_cast<size_t>(index)];
    g_row.open = false;
    g.row_counter = 0;
    g.help_now.clear();
    if (g.nav_page != index) {  // a new page starts on its first row
        g.nav_page = index;
        g.nav_row = 0;
        g.nav_col = 0;
    }
    struct Closer {
        ~Closer() {
            row_close();
            g.row_count_prev = g.row_counter;
            g.nav_adjust = 0;  // what no row took is dropped
            g.nav_activate = false;
            g.scroll_pending = false;
            g.scroll_delta = 0;
            g.help_prev = g.help_now;
        }
    } closer;
    switch (page.kind) {
        case Page::Settings: page_settings(page); break;
        case Page::Help: page_help(); break;
        case Page::Quit: page_quit(); break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------------------------
void set_visible_impl(bool visible) {
    if (!g.inited || visible == g.visible) return;
    g.visible = visible;
    if (g.host) g.host->set_suspended(visible);
    if (visible) {
        g.instance->reload();  // the launcher may have changed the files
        g.cursor_was_visible = SDL_CursorVisible();
        SDL_ShowCursor();
        // Keys that went down while the overlay was closed (or whose release it missed) must not read as held.
        ImGui::GetIO().ClearInputKeys();
        ImGui::GetIO().ClearInputMouse();
        g.just_opened = true;
        g.nav_row = 0;
        g.nav_col = 0;
        g.lists.clear();
        g.lists_at = ImGui::GetTime();
        g.pad_first = g.host && !g.host->list("gamepads").empty();  // a pad is plugged in: its bindings come first
        g.error.clear();
    } else {
        cancel_capture();
        flush_pending();
        g.armed_until = 0.0;
        if (!g.cursor_was_visible) SDL_HideCursor();
    }
}

void draw_panel() {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    const float fs = ImGui::GetFontSize();
    const bool editing = io.WantTextInput;  // a text field is being edited: Esc and Page Up / Down are its own

    theme::begin_frame(display);
    theme::draw_backdrop(ImGui::GetBackgroundDrawList(), display);

    if (ImGui::GetTime() - g.lists_at > kListRefresh) {
        g.lists.clear();
        g.lists_at = ImGui::GetTime();
    }

    // Capture first, so that a pad button that ended a capture this frame cannot also close the panel below.
    const bool capture_was_active = g.cap.active;
    poll_capture();

    // An open popup uses Esc / B to close itself; only otherwise do they close the panel.
    const bool popup_open = ImGui::IsPopupOpen(static_cast<ImGuiID>(0), ImGuiPopupFlags_AnyPopup);
    if (!capture_was_active && !g.cap.active && !popup_open && !editing) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            set_visible_impl(false);
            return;
        }
        // Page Up / Page Down and LB / RB switch pages.
        int step = 0;
        const int count = static_cast<int>(g.pages.size());
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) step = 1;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) step = -1;
        if (step != 0) g.goto_page = (g.page + step + count) % count;
    }

    read_nav_input();
    const theme::Layout layout = theme::layout(display, fs);
    ImGui::SetNextWindowPos(layout.pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(layout.size, ImGuiCond_Always);
    if (g.just_opened) {
        ImGui::SetNextWindowFocus();
        g.just_opened = false;
    }
    const ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin(kText::title, nullptr, window_flags)) {
        // The panel's frame and title are drawn first, so the widgets go over them; the clip is lifted for the ornaments
        // that sit on the frame's corners.
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const ImVec2 wmax(wp.x + ws.x, wp.y + ws.y);
        const float unit = fs / 17.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRectFullScreen();
        theme::draw_panel_frame(dl, wp, wmax, unit);
        const float below = theme::draw_title(dl, wp, wmax, kText::title, unit);
        char hints[256];
        std::snprintf(hints, sizeof(hints), "Enter / %s  Select        Esc / %s  Close        PgUp PgDn / %s %s  Page",
                      pad_display_name("A", g.glyphs).c_str(), pad_display_name("B", g.glyphs).c_str(),
                      pad_display_name("LB", g.glyphs).c_str(), pad_display_name("RB", g.glyphs).c_str());
        // The help of the focused setting replaces the hints.
        theme::draw_footer(dl, wp, wmax, g.help_prev.empty() ? hints : g.help_prev.c_str(), unit);
        dl->PopClipRect();
        ImGui::SetCursorPosY(std::max(below - wp.y, ImGui::GetStyle().WindowPadding.y));
        if (ImGui::BeginTabBar("##pages", ImGuiTabBarFlags_FittingPolicyShrink)) {
            for (int i = 0; i < static_cast<int>(g.pages.size()); ++i) {
                const ImGuiTabItemFlags flags = g.goto_page == i ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
                if (!ImGui::BeginTabItem(g.pages[static_cast<size_t>(i)].name.c_str(), nullptr, flags)) continue;
                g.page = i;
                if (g.last_page != i) {  // the page changed: nothing half done goes with it
                    if (g.cap.active && g.cap.page != i) cancel_capture();
                    flush_pending();
                    g.last_page = i;
                }
                const float footer = fs * 2.6f + (g.error.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing() * 2.2f);
                if (ImGui::BeginChild("##body", ImVec2(0.0f, -footer), ImGuiChildFlags_NavFlattened)) draw_page(i);
                ImGui::EndChild();
                if (!g.error.empty()) error_text(g.error);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        g.goto_page = -1;
    }
    ImGui::End();
}

void draw_stats(double fps) {
    const float margin = ImGui::GetFontSize() * 0.5f;
    ImGui::SetNextWindowPos(ImVec2(margin, margin));
    ImGui::SetNextWindowBgAlpha(0.5f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##stats", nullptr, flags)) ImGui::Text("%.0f FPS", fps);
    ImGui::End();
}

bool is_gamepad_event(uint32_t t) {
    return t == SDL_EVENT_GAMEPAD_BUTTON_DOWN || t == SDL_EVENT_GAMEPAD_BUTTON_UP || t == SDL_EVENT_GAMEPAD_AXIS_MOTION ||
           t == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN || t == SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION ||
           t == SDL_EVENT_GAMEPAD_TOUCHPAD_UP || t == SDL_EVENT_GAMEPAD_SENSOR_UPDATE;
}

bool is_input_event(uint32_t t) {
    switch (t) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_TEXT_EDITING:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_MOTION:
            return true;
        default:
            return is_gamepad_event(t);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Building the pages from the manifest
// ---------------------------------------------------------------------------------------------------------------
std::string substitute(std::string path, const Paths& p) {
    const std::pair<const char*, const std::string*> keys[] = {{"{data}", &p.data},           {"{install}", &p.install},
                                                                {"{home}", &p.home},           {"{documents}", &p.documents},
                                                                {"{local}", &p.local},         {"{config}", &p.config}};
    for (const auto& [key, value] : keys) {
        const std::string k = key;
        for (size_t at = path.find(k); at != std::string::npos; at = path.find(k, at + value->size())) path.replace(at, k.size(), *value);
    }
    return path;
}

// The tabs of the launcher, in its order; a page exists only when it has a setting the overlay can edit (the command-line
// ones, `in: "args"`, are the launcher's).
void build_pages(const Manifest& m, const Paths& paths) {
    g.pages.clear();
    for (const char* tab : {"Display", "Graphics", "Audio", "Controls", "Saves", "Game"}) {
        Page page;
        page.name = tab;
        for (size_t i = 0; i < m.settings.size(); ++i) {
            const Setting& s = m.settings[i];
            if (s.config == "args") continue;
            const bool known = s.tab == "Display" || s.tab == "Graphics" || s.tab == "Audio" || s.tab == "Controls" || s.tab == "Saves";
            if (s.tab == tab || (!known && std::string(tab) == "Game")) {
                page.settings.push_back(static_cast<int>(i));
            }
        }
        if (!page.settings.empty()) g.pages.push_back(std::move(page));
    }
    Page help;
    help.kind = Page::Help;
    help.name = kText::help_page;
    g.pages.push_back(std::move(help));
    Page quit;
    quit.kind = Page::Quit;
    quit.name = kText::quit_page;
    g.pages.push_back(std::move(quit));

    // Where the files are: the first path of each config that exists, else the first one.
    g.help_files.clear();
    for (const ConfigFile& c : m.configs) {
        std::string chosen;
        for (const std::string& p : c.paths) {
            const std::string resolved = substitute(p, paths);
            std::error_code ec;
            if (chosen.empty()) chosen = resolved;
            if (std::filesystem::exists(resolved, ec)) {
                chosen = resolved;
                break;
            }
        }
        if (!chosen.empty()) g.help_files.push_back(chosen);
    }
}

}  // namespace

struct Overlay::Impl {};

Overlay::Overlay() : impl_(std::make_unique<Impl>()) {}

Overlay::~Overlay() {
    if (!g.inited) return;
    set_visible_impl(false);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g = State();
}

std::unique_ptr<Overlay> Overlay::create(SDL_Window* window, const Options& options, std::string& error) {
    if (g.inited) {
        error = "an overlay already exists in this process";
        return nullptr;
    }
    if (!window) {
        error = "no window";
        return nullptr;
    }
    std::ifstream file(options.manifest_path, std::ios::binary);
    if (!file) {
        error = "cannot read " + options.manifest_path;
        return nullptr;
    }
    std::stringstream text;
    text << file.rdbuf();
    Manifest manifest;
    if (!Manifest::parse(text.str(), manifest, error)) return nullptr;

    g = State();
    build_pages(manifest, options.paths);
    g.instance = std::make_unique<Instance>(std::move(manifest), options.paths);
    g.host = options.host;
    g.window = window;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no .ini, no log: the overlay leaves nothing on disk
    io.LogFilename = nullptr;
    theme::load_font(io);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    if (!ImGui_ImplSDL3_InitForOpenGL(window, SDL_GL_GetCurrentContext())) {
        error = "ImGui's SDL3 backend did not start";
        ImGui::DestroyContext();
        g = State();
        return nullptr;
    }
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
    if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        error = "ImGui's OpenGL 3 backend did not start (is an OpenGL 3.3 context current?)";
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        g = State();
        return nullptr;
    }
    g.base_style = std::make_unique<ImGuiStyle>();
    theme::apply(*g.base_style, kBaseFontSize);
    g.inited = true;
    refresh_cache();
    return std::unique_ptr<Overlay>(new Overlay());
}

bool Overlay::visible() const { return g.inited && g.visible; }

void Overlay::set_visible(bool visible) { set_visible_impl(visible); }

bool Overlay::quit_requested() const { return g.quit; }

void Overlay::set_palette(const Palette& palette) {
    theme::set_palette(palette);
    if (!g.inited) return;
    theme::apply(*g.base_style, kBaseFontSize);
    g.scale = 0.0f;  // the live style is rebuilt from the base style on the next draw
}

Instance& Overlay::instance() { return *g.instance; }

bool Overlay::process_event(const SDL_Event& e) {
    if (!g.inited) return false;
    const uint32_t t = e.type;

    // F1 toggles the overlay; its press and release never reach the game.
    if ((t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP) && e.key.key == SDLK_F1) {
        if (t == SDL_EVENT_KEY_DOWN && !e.key.repeat) set_visible_impl(!g.visible);
        return true;
    }

    if (!g.visible) {
        // The backend rebuilds its list of gamepads on these, also while nothing is drawn.
        if (t == SDL_EVENT_GAMEPAD_ADDED || t == SDL_EVENT_GAMEPAD_REMOVED) ImGui_ImplSDL3_ProcessEvent(&e);
        return false;
    }

    const bool capturing = g.host && g.host->capturing();
    const bool is_key = t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP;

    // Esc abandons a capture, whatever it waits for (so Esc cannot be bound; it closes the panel).
    if (capturing && t == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) {
        if (!e.key.repeat) cancel_capture();
        return true;
    }

    if (capturing && !g.cap.pad && is_key) {
        // The key belongs to the host's capture. A release still reaches ImGui, or the key that started the capture
        // (Enter on a focused chip) would stay down for it; a repeat of that key must not be captured.
        if (t == SDL_EVENT_KEY_UP) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            return false;
        }
        return e.key.repeat;
    }
    if (capturing && g.cap.pad && is_gamepad_event(t)) return false;  // for the host's capture

    ImGui_ImplSDL3_ProcessEvent(&e);
    return is_input_event(t);
}

void Overlay::draw(int window_w, int window_h, double game_fps) {
    if (!g.inited) return;
    // The Guide button (or a combination): polled here, so it works with the overlay closed too.
    if (g.host && g.host->take_toggle_request()) set_visible_impl(!g.visible);
    refresh_cache();
    if (!g.visible && !g.stats_on) return;

    int points_h = 0;
    SDL_GetWindowSize(g.window, nullptr, &points_h);
    if (points_h <= 0) points_h = window_h;
    const float scale = std::clamp(static_cast<float>(points_h) / kReferenceHeight, 0.75f, 3.0f);
    if (std::fabs(scale - g.scale) > 0.004f) apply_scale(scale);

    // Gamepad navigation only while the panel is open and no capture waits for a pad input; the backend must not
    // touch the mouse cursor while the overlay is closed and only draws the counter.
    ImGuiIO& io = ImGui::GetIO();
    // The button that ends a pad capture is still down when the capture is over: ImGui would read it as a new press on
    // the focused chip and start another capture. Navigation stays off until every pad button was released.
    if (g.cap.active && g.cap.pad) g.pad_hold = true;
    if (g.pad_hold && !g.cap.active) {
        int count = 0;
        bool down = false;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
            for (int i = 0; i < count && !down; ++i)
                if (SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]))
                    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && !down; ++b)
                        down = SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b));
            SDL_free(ids);
        }
        if (!down) g.pad_hold = false;
    }
    const bool pad_nav = g.visible && !g.cap.active && !g.pad_hold;
    io.ConfigFlags = pad_nav ? (io.ConfigFlags | ImGuiConfigFlags_NavEnableGamepad)
                             : (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad);
    io.ConfigFlags = g.visible ? (io.ConfigFlags & ~ImGuiConfigFlags_NoMouseCursorChange)
                               : (io.ConfigFlags | ImGuiConfigFlags_NoMouseCursorChange);
    (void)window_w;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (g.visible) draw_panel();
    if (g.stats_on) draw_stats(game_fps);
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

}  // namespace torecomp::overlay
