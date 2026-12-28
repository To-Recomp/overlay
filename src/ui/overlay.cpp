// SPDX-License-Identifier: MIT
// The in-game settings overlay: Dear ImGui over the program's window and OpenGL context (see
// include/torecomp/overlay/overlay.h), drawn as the Penpot design "overlay" says (theme.h): a navigation on the left,
// one page of titled cards on the right, a dropdown menu and two confirmation dialogs on top. Its pages and rows come
// from the game's manifest (settings with their `page`, groups as the cards' titles) and from what the program fills
// through Host::sections; what the program has to do itself (devices, key capture, applying files) goes through Host.
//
// Input: while the overlay is open every keyboard / mouse / gamepad event is consumed (process_event returns true) and
// the host is told to hand the game a controller at rest (Host::set_suspended). The gamepad is read by ImGui's SDL3
// backend itself (ImGui_ImplSDL3_GamepadMode_AutoAll: it opens its own SDL_Gamepad handles, which SDL allows next to
// the ones the program owns) and drives the navigation only while the panel is open and no rebinding capture runs;
// the host stays the single owner of the pads for the game and for captures.
//
// The overlay keeps no setting of its own: every change is one Instance call (the file is edited in place) followed
// by Host::changed. There is one overlay per process, because ImGui's context is global.
//
// Everything is drawn by hand with the draw lists (theme.cpp has the components); ImGui is only the window, the scroll
// area, the hit tests and the text field.
#include "torecomp/overlay/overlay.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include "imgui_internal.h"  // the key ownership calls
#include "strings.h"
#include "theme.h"

namespace torecomp::overlay {
namespace {

namespace th = theme;
using th::tok::row_h;
using str::tr;
using Id = str::Id;

constexpr double kCaptureTimeout = 5.0;
constexpr double kListRefresh = 2.0;
constexpr double kHostRefresh = 0.5;
constexpr double kConfirmWindow = 4.0;
constexpr double kSliderCommitInterval = 0.1;  // a dragged slider writes the file at most this often
constexpr ImGuiID kNavOwner = 0x0E57;
constexpr float kMinScale = 0.8f;  // below this the text is too small to read; the panel then follows the window instead

// ---------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------
enum class Group { Display, Controls, Data, Extras, None };

struct PageDef {
    const char* id;
    Group group;
    th::Icon icon;
    Id title;
};

// The navigation, top to bottom. Restart and Quit sit at the foot of it (see `Page::Kind`).
constexpr PageDef kPageDefs[] = {
    {"video", Group::Display, th::Icon::Monitor, Id::page_video},
    {"speed", Group::Display, th::Icon::FastForward, Id::page_speed},
    {"capture", Group::Display, th::Icon::Camera, Id::page_capture},
    {"audio", Group::Display, th::Icon::Speaker, Id::page_audio},
    {"controls", Group::Controls, th::Icon::Gamepad, Id::page_controls},
    {"language", Group::Controls, th::Icon::Globe, Id::page_language},
    {"memory-card", Group::Data, th::Icon::Card, Id::page_memory_card},
    {"quick-saves", Group::Data, th::Icon::Save, Id::page_quick_saves},
    {"mods", Group::Extras, th::Icon::Cube, Id::page_mods},
    {"cheats", Group::Extras, th::Icon::Wand, Id::page_cheats},
    {"game", Group::Extras, th::Icon::Gamepad, Id::page_game},
    {"help", Group::None, th::Icon::Help, Id::page_help},
};

struct Page {
    enum Kind { Normal, Restart, Quit } kind = Normal;
    const PageDef* def = nullptr;  // null for Restart and Quit
    std::vector<int> settings;     // indices into manifest().settings, in manifest order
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

struct HostCache {
    std::vector<HostSection> sections;
    double at = -1e9;
    bool dirty = true;
};

// The dropdown menu that is open (at most one), drawn above everything.
struct Menu {
    bool open = false;
    std::string key;            // which control opened it
    ImVec2 min{}, max{};        // the dropdown's rectangle
    std::vector<std::string> items;
    int current = -1;
    int hot = 0;                // the highlighted option
    int top = 0;                // the first option shown, when there are more than fit
    std::function<void(int)> pick;
};

enum class Modal { None, Restart, Quit };

struct Input {  // what the keys and the pad said this frame
    bool up = false, down = false, left = false, right = false, activate = false, back = false;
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

    float u = 1.0f;       // pixels per design pixel, for the panel
    float side_scroll = 0.0f;  // how far the sidebar's list of pages is scrolled
    float hud_u = 1.0f;   // the same for the statistics

    // What the files say, read again only when Instance::generation() changes.
    uint64_t cache_generation = ~uint64_t{0};
    std::vector<Value> values;
    std::vector<char> enabled;
    std::string glyphs = "GameCube";  // input/glyphs: which controller's button names to show
    int stats_mode = 0;               // video/stats: 0 off, 1 fps, 2 detailed
    std::vector<SDL_Keycode> toggle_keys;  // overlay/key: the keys that open and close the panel (F1 when the game declares none)
    std::string toggle_name = "F1";        // the first of them, for the hints
    float user_scale = 1.0f;          // overlay/scale

    std::vector<Page> pages;
    int page = 0;
    int goto_page = -1;
    int last_page = -1;
    std::string error;
    std::string notice;   // the outcome of a state action that went well, shown like an error but not in its colour
    std::string toast;    // Overlay::notify while the menu is closed: drawn over the game until `toast_until`
    bool toast_error = false;
    double toast_until = 0.0;  // seconds on the steady clock
    bool paused = false;  // open with pause_in_menu on: what the host was last told through Host::set_paused
    struct StateCache {
        int slot = 0;
        StateSlot info;
        double at = -1e9;
    } states;
    Capture cap;

    std::map<std::string, std::vector<std::string>> lists;  // Host::list results, refreshed every kListRefresh seconds
    double lists_at = -1e9;
    std::map<std::string, HostCache> host_cache;
    bool pad_first = false;  // a pad was connected when the panel opened: its bindings come first
    bool pad_hold = false;   // a pad capture ended: navigation waits until the pad's buttons are released

    std::string armed_key;   // the "click again" button that was clicked once
    double armed_until = 0.0;
    Pending pending;
    Menu menu;
    Modal modal = Modal::None;
    int modal_focus = 0;  // 0: Cancel, 1: the confirm button

    char text_buf[260] = {};
    std::map<std::string, std::array<char, 260>> host_text;  // the text fields of the host's rows, by page:id: each keeps what is being typed

    // Console-style navigation: one row has the focus; Up / Down move it, Left / Right change its value, A / Enter act.
    Input in;
    int nav_row = 0;
    int nav_col = 0;          // the button of a row with several (the last one of a bindings row is Clear)
    int nav_page = -1;        // the page the focus belongs to
    bool nav_visible = true;  // the focus ring shows (keys or pad were used last, not the mouse)
    int row_counter = 0;      // rows drawn so far this frame
    int row_count_prev = 0;   // rows of the page last frame
    int nav_adjust = 0;       // -1 / +1: Left / Right pressed this frame, until a row takes it
    bool nav_activate = false;
    bool scroll_pending = false;  // keep the focused row in view
    int scroll_delta = 0;         // pages without rows: Up / Down scroll
    float scroll_y = 0.0f, scroll_max = 0.0f;  // of the page, for the scrollbar

    std::array<float, 1024> frame_times{};  // seconds, a ring, for the detailed statistics
    size_t frames = 0;
    // The detailed statistics: the host's figures and the lowest frame rates of the ring, refreshed about four times a second.
    HostStats host_stats;
    bool host_stats_ok = false;
    double stats_at = -1.0;
    float low1_s = 0.0f, low01_s = 0.0f, longest_s = 0.0f, mean_s = 0.0f;  // frame times: the 99th and 99.9th percentile, the longest, the mean
    int menu_opened_frame = -1;   // the frame the menu / dialog opened on: the click or key that opened it must not also act in it
    int modal_opened_frame = -1;
};

State g;

const Setting& setting(int i) { return g.instance->manifest().settings[static_cast<size_t>(i)]; }

// ---------------------------------------------------------------------------------------------------------------
// Texts: the manifest's, in the overlay's language when the setting has a translation
// ---------------------------------------------------------------------------------------------------------------
const Localized* localized(const Setting& s) {
    const auto it = s.l10n.find(str::language());
    return it == s.l10n.end() ? nullptr : &it->second;
}
const std::string& label_of(const Setting& s) {
    const Localized* l = localized(s);
    return l && !l->label.empty() ? l->label : s.label;
}
const std::string& help_of(const Setting& s) {
    const Localized* l = localized(s);
    return l && !l->help.empty() ? l->help : s.help;
}
const std::string& group_of(const Setting& s) {
    const Localized* l = localized(s);
    return l && !l->group.empty() ? l->group : s.group;
}
std::string choice_label(const Setting& s, size_t i) {
    const Localized* l = localized(s);
    if (l && i < l->choices.size() && !l->choices[i].empty()) return l->choices[i];
    return s.choices[i].label;
}
std::string choice_warning(const Setting& s, size_t i) {
    const Localized* l = localized(s);
    if (l && i < l->warnings.size() && !l->warnings[i].empty()) return l->warnings[i];
    return s.choices[i].warning;
}
std::string action_label(const Setting& s, size_t i) {
    const Localized* l = localized(s);
    if (l && i < l->actions.size() && !l->actions[i].empty()) return l->actions[i];
    return s.bindings.actions[i].label;
}
std::string empty_label_of(const Setting& s) {
    const Localized* l = localized(s);
    return l && !l->empty_label.empty() ? l->empty_label : s.dynamic->empty_label;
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
    const std::string mode = stats ? unquote(*stats) : "off";
    g.stats_mode = mode == "fps" ? 1 : mode == "detailed" ? 2 : 0;
    // The keys that open the panel: the action bound to `overlay/key` (a bindings setting of the game), else F1.
    g.toggle_keys.clear();
    g.toggle_name.clear();
    for (size_t i = 0; i < count && g.toggle_keys.empty(); ++i) {
        const Setting& s = setting(static_cast<int>(i));
        for (const BindingAction& action : s.bindings.actions) {
            if (action.key != "overlay/key") continue;
            for (const std::string& name : g.instance->keys(s, action)) {
                const SDL_Keycode code = SDL_GetKeyFromName(name.c_str());
                if (code == SDLK_UNKNOWN || code == SDLK_ESCAPE) continue;
                g.toggle_keys.push_back(code);
                if (g.toggle_name.empty()) g.toggle_name = name;
            }
        }
    }
    if (g.toggle_keys.empty()) g.toggle_keys.push_back(SDLK_F1), g.toggle_name = "F1";
    const std::optional<std::string> language = g.instance->raw("main", "overlay/language");
    str::set_language(language ? unquote(*language) : "en");
    const std::optional<std::string> scale = g.instance->raw("main", "overlay/scale");
    const double v = scale ? std::atof(unquote(*scale).c_str()) : 1.0;
    g.user_scale = v >= 0.5 && v <= 3.0 ? static_cast<float>(v) : 1.0f;
}

// The menu is open and the player did not turn `emulation/pause_in_menu` off (absent: on): the host freezes the game.
void update_paused() {
    bool want = false;
    if (g.visible) {
        const std::optional<std::string> v = g.instance->raw("main", "emulation/pause_in_menu");
        want = !v || unquote(*v) != "false";
    }
    if (want == g.paused) return;
    g.paused = want;
    if (g.host && g.host->supports(capability::pause)) g.host->set_paused(want);
}

// A write went through (or not): the program re-reads its files, or the player sees why not.
void update_paused();

void written(const Setting& s, bool ok, const std::string& error) {
    if (ok) {
        g.error.clear();
        if (g.host) g.host->changed(s);
        update_paused();
    } else {
        g.error = error.empty() ? tr(Id::save_failed) : error;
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

// What the host fills a page with, asked at most every kHostRefresh seconds (at once after a row event).
const std::vector<HostSection>& host_sections(const std::string& page) {
    static const std::vector<HostSection> none;
    if (!g.host) return none;
    HostCache& c = g.host_cache[page];
    const double now = ImGui::GetTime();
    if (c.dirty || now - c.at > kHostRefresh) {
        c.sections = g.host->sections(page);
        c.at = now;
        c.dirty = false;
    }
    return c.sections;
}

// ---------------------------------------------------------------------------------------------------------------
// Console-style navigation. A page is a list of rows; exactly one has the focus. A row takes the Left / Right and A
// presses of the frame when it has the focus (and is not greyed out).
// ---------------------------------------------------------------------------------------------------------------
struct RowState {
    bool open = false;
    bool enabled = true;
    int index = -1;
} g_row;

bool row_focused() { return g_row.open && g_row.index == g.nav_row; }

bool take_adjust(int& dir) {
    if (!row_focused() || !g_row.enabled || g.nav_adjust == 0 || g.menu.open || g.modal != Modal::None) return false;
    dir = g.nav_adjust;
    g.nav_adjust = 0;
    return true;
}

bool take_activate() {
    if (!row_focused() || !g_row.enabled || !g.nav_activate || g.menu.open || g.modal != Modal::None) return false;
    g.nav_activate = false;
    return true;
}

int step_index(int index, int dir, int count) {
    if (index < 0) return dir > 0 ? 0 : count - 1;
    return (index + count + dir) % count;
}

// ---------------------------------------------------------------------------------------------------------------
// Layout helpers: a page is a column of sections (a title and a card of rows). `y` is the screen position of the next
// thing to place, inside the scroll area.
// ---------------------------------------------------------------------------------------------------------------
struct CardState {
    float x0 = 0, x1 = 0;  // the card's outer rectangle
    float top = 0;         // where the card starts
    float y = 0;           // where the next row starts
    int rows = 0;
    int sections = 0;      // sections drawn so far on the page
    float y_page = 0;      // where the next section starts
};
CardState g_card;

struct RowFrame {
    float x0 = 0, x1 = 0;  // the room of the row inside the card's padding
    float top = 0, h = 0;
    bool enabled = true;
    bool focus = false;    // the pad / keyboard cursor is on this row
};

ImDrawList* dl() { return ImGui::GetWindowDrawList(); }

ImU32 text_color(bool enabled = true) { return th::u32(th::palette().text, enabled ? 1.0f : 0.4f); }
ImU32 muted_color(bool enabled = true) { return th::u32(th::palette().text_muted, enabled ? 1.0f : 0.5f); }

// The page under an open dropdown menu or dialog does not see the mouse: the click that picks an option must not also press the button beneath it.
bool page_blocked() { return (g.menu.open && g.menu_opened_frame != ImGui::GetFrameCount()) || (g.modal != Modal::None && g.modal_opened_frame != ImGui::GetFrameCount()); }

bool hit(const char* id, ImVec2 min, ImVec2 max, bool* hot = nullptr, bool* held = nullptr) {
    if (page_blocked()) {
        if (hot) *hot = false;
        if (held) *held = false;
        return false;
    }
    ImGui::SetCursorScreenPos(min);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, max.x - min.x), std::max(1.0f, max.y - min.y)));
    if (hot) *hot = ImGui::IsItemHovered();
    if (held) *held = ImGui::IsItemActive();
    return pressed;
}

void section_begin(const std::string& title) {
    const float u = g.u;
    if (g_card.sections > 0) g_card.y_page += 18.0f * u;
    float y = g_card.y_page;
    if (!title.empty()) {
        th::text(dl(), th::semibold(), th::tok::font_control * u, ImVec2(g_card.x0, y), text_color(), title.c_str());
        y += 18.0f * u + th::tok::space_sm * u;
    }
    g_card.top = y;
    g_card.y = y + 10.0f * u;
    g_card.rows = 0;
    ++g_card.sections;
    dl()->ChannelsSplit(2);
    dl()->ChannelsSetCurrent(1);
}

void section_end() {
    const float u = g.u;
    const float bottom = g_card.y + 10.0f * u;
    dl()->ChannelsSetCurrent(0);
    th::card(dl(), ImVec2(g_card.x0, g_card.top), ImVec2(g_card.x1, bottom), u);
    dl()->ChannelsMerge();
    g_card.y_page = bottom;
}

// A paragraph under a card (or alone): an explanation, an empty state.
void section_note(const std::string& text) {
    const float u = g.u;
    const float y = g_card.y_page + th::tok::space_sm * u;
    const float size = th::tok::font_caption * u, wrap = g_card.x1 - g_card.x0;
    const float h = th::text_wrapped(dl(), th::regular(), size, ImVec2(g_card.x0, y), muted_color(), text.c_str(), wrap);
    g_card.y_page = y + h;
}

// Starts a row: the label and its description at the left, `control_w` reserved at the right. Returns where it is.
RowFrame row_begin(const std::string& label, const std::string& help, bool enabled, float control_w, bool focusable = true, ImU32 help_color = 0) {
    const float u = g.u;
    RowFrame r;
    r.x0 = g_card.x0 + th::tok::space_lg * u;
    r.x1 = g_card.x1 - th::tok::space_lg * u;
    r.top = g_card.y;
    r.enabled = enabled;
    const float wrap = std::max(120.0f * u, r.x1 - r.x0 - control_w - (control_w > 0 ? 24.0f * u : 0.0f));
    const float label_size = th::tok::font_body * u, help_size = th::tok::font_caption * u;
    const float label_h = th::wrapped_height(th::semibold(), label_size, label.c_str(), wrap);
    const float help_h = help.empty() ? 0.0f : th::wrapped_height(th::regular(), help_size, help.c_str(), wrap) + 3.0f * u;
    const float block = label_h + help_h;
    r.h = std::max(row_h * u, block + 20.0f * u);
    if (g_card.rows > 0) th::divider(dl(), r.x0, r.x1, r.top, u);
    float y = r.top + (r.h - block) * 0.5f;
    th::text_wrapped(dl(), th::semibold(), label_size, ImVec2(r.x0, y), text_color(enabled), label.c_str(), wrap);
    if (!help.empty())
        th::text_wrapped(dl(), th::regular(), help_size, ImVec2(r.x0, y + label_h + 3.0f * u), help_color ? help_color : muted_color(enabled),
                         help.c_str(), wrap);
    g_row = RowState{};
    if (focusable) {
        g_row.open = true;
        g_row.enabled = enabled;
        g_row.index = g.row_counter++;
        r.focus = g.nav_visible && g_row.index == g.nav_row && enabled;
        if (g.scroll_pending && g_row.index == g.nav_row) {  // the focus moved: bring the row into view
            ImGui::SetCursorScreenPos(ImVec2(r.x0, r.top));
            ImGui::SetScrollHereY(0.5f);
            g.scroll_pending = false;
        }
    }
    return r;
}

void row_end(RowFrame& r) {
    // The mouse moves the focus onto the row it passes over (not while it rests, so the pad keeps it).
    const ImGuiIO& io = ImGui::GetIO();
    if (g_row.open && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        io.MousePos.x >= g_card.x0 && io.MousePos.x < g_card.x1 && io.MousePos.y >= r.top && io.MousePos.y < r.top + r.h) {
        g.nav_row = g_row.index;
        g.nav_visible = false;
    }
    g_row.open = false;
    g_card.y += r.h;
    ++g_card.rows;
}

float row_mid(const RowFrame& r, float h) { return r.top + (r.h - h) * 0.5f; }

// ---------------------------------------------------------------------------------------------------------------
// Controls
// ---------------------------------------------------------------------------------------------------------------
bool ctl_toggle(const RowFrame& r, const char* id, bool& on) {
    const float u = g.u;
    const ImVec2 min(r.x1 - th::tok::toggle_w * u, row_mid(r, th::tok::toggle_h * u));
    const ImVec2 max(min.x + th::tok::toggle_w * u, min.y + th::tok::toggle_h * u);
    bool hot = false;
    bool changed = false;
    if (hit(id, min, max, &hot)) {
        on = !on;
        changed = true;
    }
    int dir = 0;
    if (take_adjust(dir)) {
        const bool want = dir > 0;
        changed = changed || want != on;
        on = want;
    } else if (take_activate()) {
        on = !on;
        changed = true;
    }
    th::toggle(dl(), min, on, hot && r.enabled, r.focus, r.enabled, u);
    return changed;
}

void open_menu(const std::string& key, ImVec2 min, ImVec2 max, std::vector<std::string> items, int current, std::function<void(int)> pick) {
    Menu m;
    m.open = true;
    m.key = key;
    m.min = min;
    m.max = max;
    m.items = std::move(items);
    m.current = current;
    m.hot = std::max(0, current);
    m.pick = std::move(pick);
    g.menu = std::move(m);
    g.menu_opened_frame = ImGui::GetFrameCount();
}

// A dropdown: a click or A opens the menu of `items`; Left / Right step through them without opening it.
void ctl_dropdown(const RowFrame& r, const std::string& key, const std::vector<std::string>& items, int current, std::function<void(int)> pick) {
    const float u = g.u;
    const float w = 240.0f * u, h = th::tok::control_h * u;
    const ImVec2 min(r.x1 - w, row_mid(r, h)), max(r.x1, min.y + h);
    const bool open = g.menu.open && g.menu.key == key;
    bool hot = false;
    const bool pressed = hit(key.c_str(), min, max, &hot);
    const std::string shown = current >= 0 && current < static_cast<int>(items.size()) ? items[static_cast<size_t>(current)] : "-";
    th::dropdown(dl(), min, max, shown.c_str(), open, hot && r.enabled, r.focus, r.enabled, u);
    if (items.empty()) return;
    int dir = 0;
    if (take_adjust(dir)) {
        pick(step_index(current, dir, static_cast<int>(items.size())));
    } else if (pressed || take_activate()) {
        if (open) g.menu.open = false;
        else open_menu(key, min, max, items, current, std::move(pick));
    }
}

// A button of the design, right edge at `right`; returns true when clicked.
bool ctl_button(const RowFrame& r, const char* id, const char* label, float right, th::ButtonStyle style, bool focus, bool enabled, float* width_out = nullptr) {
    const float u = g.u;
    const float w = th::button_width(label, u), h = th::tok::control_h * u;
    const ImVec2 min(right - w, row_mid(r, h)), max(right, min.y + h);
    bool hot = false;
    const bool pressed = enabled && hit(id, min, max, &hot);
    th::button(dl(), min, max, label, style, hot, focus, enabled, u);
    if (width_out) *width_out = w;
    return pressed;
}

// "Click again" buttons: the first click arms for kConfirmWindow seconds, the second one inside it acts.
bool armed(const std::string& key) { return g.armed_key == key && ImGui::GetTime() < g.armed_until; }
bool confirm_click(const std::string& key) {
    if (armed(key)) {
        g.armed_until = 0.0;
        return true;
    }
    g.armed_key = key;
    g.armed_until = ImGui::GetTime() + kConfirmWindow;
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
        g.error = tr(Id::no_host);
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
    // The button that ended a pad capture is still down: it must not also act on the focused row.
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

std::string bound_text(const std::vector<std::string>& names, bool pad) {
    if (names.empty()) return tr(Id::none_bound);
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : " / ") + (pad ? pad_display_name(n, g.glyphs) : n);
    return out;
}

// One row per action: its name, what it is bound to under it, and at the right one Edit button per bound name (Add for
// a free slot) and Clear. On the focused row Left / Right move between the buttons, A acts.
// The bindings of one group (a keyboard setting and a gamepad one: `icon`, same `group`) as a single list: one row a control, and on it, side by side, one
// button a device showing the input (several, if the file holds several, shown together). A click waits for the next input, which replaces what was there
// (Esc cancels); a right click clears it.
void draw_merged_bindings(const std::vector<int>& members, bool on) {
    const float u = g.u;
    // The controls, in the order the first setting lists them, then those only the next ones have; matched by their English label.
    std::vector<std::string> labels;
    for (const int idx : members)
        for (const BindingAction& a : setting(idx).bindings.actions)
            if (std::find(labels.begin(), labels.end(), a.label) == labels.end()) labels.push_back(a.label);
    const float button_w = 150.0f * u, gap = th::tok::space_sm * u;  // fixed widths: a device's column is the same on every row
    // One column a device: settings with the same icon (the speed controls and the state controls, both for the keyboard) share it.
    std::vector<std::string> icons;
    std::vector<int> member_column;
    for (const int idx : members) {
        const std::string& icon = setting(idx).icon;
        auto it = std::find(icons.begin(), icons.end(), icon);
        if (it == icons.end()) it = icons.insert(icons.end(), icon);
        member_column.push_back(static_cast<int>(it - icons.begin()));
    }
    const int columns = static_cast<int>(icons.size());
    const auto column_right = [&](float x1, int column) { return x1 - float(columns - 1 - column) * (button_w + gap); };
    // The pictogram of each device once, at the head of its column.
    {
        RowFrame head;
        head.x0 = g_card.x0 + th::tok::space_lg * u;
        head.x1 = g_card.x1 - th::tok::space_lg * u;
        head.top = g_card.y;
        head.h = 44.0f * u;
        for (int c = 0; c < columns; ++c)
            th::icon(dl(), icons[static_cast<size_t>(c)] == "keyboard" ? th::Icon::Keyboard : th::Icon::Gamepad,
                     ImVec2(column_right(head.x1, c) - button_w * 0.5f, head.top + head.h * 0.5f + 2.0f * u), 24.0f * u, th::u32(th::palette().accent));
        g_row = RowState{};
        row_end(head);
    }
    for (size_t li = 0; li < labels.size(); ++li) {
        struct Device {
            int setting, action;
            bool pad, bound;
            std::string text;
            int column;
        };
        std::vector<Device> devices;
        std::string row_label;
        bool waiting_here = false;
        std::string waiting_text;
        for (size_t mi = 0; mi < members.size(); ++mi) {
            const int idx = members[mi];
            const Setting& s = setting(idx);
            int a = -1;
            for (size_t k = 0; k < s.bindings.actions.size(); ++k)
                if (s.bindings.actions[k].label == labels[li]) a = static_cast<int>(k);
            if (a < 0) continue;
            if (row_label.empty()) row_label = action_label(s, static_cast<size_t>(a));
            const bool pad = s.bindings.actions[static_cast<size_t>(a)].pad;
            const std::vector<std::string> names = g.instance->keys(s, s.bindings.actions[static_cast<size_t>(a)]);
            const bool wait = g.cap.active && g.cap.setting == idx && g.cap.action == a;
            waiting_here = waiting_here || wait;
            if (wait) waiting_text = pad ? tr(Id::press_pad) : tr(Id::press_key);
            std::string text = wait ? tr(Id::press_pad_short) : names.empty() ? "-" : bound_text(names, pad);
            text = th::fit(th::semibold(), th::tok::font_control * u * 0.9f, text.c_str(), button_w - 20.0f * u);
            devices.push_back(Device{idx, a, pad, !names.empty(), std::move(text), member_column[mi]});
        }
        const float total = float(columns) * (button_w + gap) - gap;
        const std::string help = waiting_here ? waiting_text + "  " + tr(Id::press_hint) : std::string();
        RowFrame r = row_begin(row_label, help, on, total, true, waiting_here ? th::u32(th::palette().accent) : 0);
        const bool here = row_focused();
        const int count = static_cast<int>(devices.size());
        int dir = 0;
        if (here && take_adjust(dir)) g.nav_col = std::clamp(g.nav_col + dir, 0, std::max(0, count - 1));
        const bool act = here && take_activate();
        const float h = th::tok::control_h * u;
        const float top = r.top + (r.h - h) * 0.5f;
        for (int k = count; k-- > 0;) {
            const Device& dv = devices[static_cast<size_t>(k)];
            const Setting& s = setting(dv.setting);
            const BindingAction& action = s.bindings.actions[static_cast<size_t>(dv.action)];
            bool hot = false;
            char id[48];
            std::snprintf(id, sizeof(id), "mbind%zu_%d", li, k);
            const float right = column_right(r.x1, dv.column);
            const ImVec2 min(right - button_w, top), max(right, top + h);
            const bool clicked = on && hit(id, min, max, &hot);
            const bool right_click = on && hot && dv.bound && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
            const bool waiting = g.cap.active && g.cap.setting == dv.setting && g.cap.action == dv.action;
            th::button(dl(), min, max, dv.text.c_str(), waiting ? th::ButtonStyle::Primary : th::ButtonStyle::Secondary, hot, r.focus && g.nav_col == k, on, u);
            if (right_click) {
                if (g.cap.active) cancel_capture();
                write_keys(s, action, {});
            } else if (clicked || (act && g.nav_col == k)) {
                if (waiting) {
                    cancel_capture();
                } else {
                    std::vector<std::string> names = g.instance->keys(s, action);
                    if (names.size() > 1) {  // one input a device: the new one replaces them all
                        names.resize(1);
                        write_keys(s, action, names);
                    }
                    start_capture(dv.setting, dv.action, 0, dv.pad);
                }
            }
        }
        row_end(r);
    }
    // One button restores every control of the group, on every device.
    bool any_defaults = false;
    for (const int idx : members) any_defaults = any_defaults || has_defaults(setting(idx));
    if (any_defaults) {
        const std::string key = "mdefaults" + std::to_string(members.front());
        const bool is_armed = armed(key);
        const char* label = is_armed ? tr(Id::click_again) : tr(Id::restore);
        RowFrame r = row_begin(tr(Id::restore_defaults), "", on, th::button_width(label, u));
        const bool clicked = ctl_button(r, "mrestore", label, r.x1, is_armed ? th::ButtonStyle::Danger : th::ButtonStyle::Secondary, r.focus, on);
        if ((clicked || take_activate()) && confirm_click(key)) {
            if (g.cap.active) cancel_capture();
            for (const int idx : members) {
                const Setting& s = setting(idx);
                for (const BindingAction& action : s.bindings.actions) {
                    const auto it = s.defaults.find(action.key);
                    if (it != s.defaults.end()) write_keys(s, action, default_names(s, it->second));
                    if (!g.error.empty()) break;
                }
            }
        }
        row_end(r);
    }
}

void row_warning(const std::string& text);

void draw_bindings(int idx, const Setting& s, bool on) {
    const float u = g.u;
    const int max = std::max(1, s.bindings.max);
    const bool pad = !s.bindings.actions.empty() && s.bindings.actions.front().pad;
    for (size_t a = 0; a < s.bindings.actions.size(); ++a) {
        const BindingAction& action = s.bindings.actions[a];
        const std::vector<std::string> names = g.instance->keys(s, action);
        const bool waiting = g.cap.active && g.cap.setting == idx && g.cap.action == static_cast<int>(a);
        char bound[300];
        std::snprintf(bound, sizeof(bound), tr(Id::bound_to), bound_text(names, pad).c_str());
        const std::string help = waiting ? std::string(pad ? tr(Id::press_pad) : tr(Id::press_key)) + "  " + tr(Id::press_hint) : bound;
        // The buttons: `max` of them, then Clear when something is bound; their total width is reserved.
        std::vector<std::string> labels;
        for (int slot = 0; slot < max; ++slot) {
            const bool taken = static_cast<size_t>(slot) < names.size();
            labels.push_back(waiting && g.cap.slot == slot ? tr(Id::press_pad_short) : (taken || slot == 0 ? tr(Id::edit) : tr(Id::add)));
        }
        if (!names.empty()) labels.push_back(tr(Id::clear));
        float total = 0.0f;
        for (const std::string& l : labels) total += th::button_width(l.c_str(), u) + th::tok::space_sm * u;
        RowFrame r = row_begin(action_label(s, a), help, on, total - th::tok::space_sm * u, true, waiting ? th::u32(th::palette().accent) : 0);
        const bool here = row_focused();
        int dir = 0;
        const int count = static_cast<int>(labels.size());
        if (here && take_adjust(dir)) g.nav_col = std::clamp(g.nav_col + dir, 0, count - 1);
        const bool act = here && take_activate();
        float right = r.x1;
        // Drawn from the right: Clear, then the slots last to first.
        for (int b = count - 1; b >= 0; --b) {
            const bool is_clear = !names.empty() && b == count - 1;
            char id[40];
            std::snprintf(id, sizeof(id), "bind%d_%zu_%d", idx, a, b);
            float w = 0.0f;
            const bool clicked = ctl_button(r, id, labels[static_cast<size_t>(b)].c_str(), right, th::ButtonStyle::Secondary,
                                            r.focus && g.nav_col == b, on, &w);
            right -= w + th::tok::space_sm * u;
            const bool chosen = clicked || (act && g.nav_col == b);
            if (!chosen) continue;
            if (is_clear) {
                if (g.cap.active) cancel_capture();
                write_keys(s, action, {});
            } else {
                start_capture(idx, static_cast<int>(a), b, action.pad);
            }
        }
        row_end(r);
    }
    if (has_defaults(s)) {
        const std::string key = "defaults" + std::to_string(idx);
        const bool is_armed = armed(key);
        const char* label = is_armed ? tr(Id::click_again) : tr(Id::restore);
        RowFrame r = row_begin(tr(Id::restore_defaults), "", on, th::button_width(label, u));
        char id[40];
        std::snprintf(id, sizeof(id), "restore%d", idx);
        const bool clicked = ctl_button(r, id, label, r.x1, is_armed ? th::ButtonStyle::Danger : th::ButtonStyle::Secondary, r.focus, on);
        if ((clicked || take_activate()) && confirm_click(key)) {
            if (g.cap.active) cancel_capture();
            for (const BindingAction& action : s.bindings.actions) {
                const auto it = s.defaults.find(action.key);
                if (it != s.defaults.end()) write_keys(s, action, default_names(s, it->second));
                if (!g.error.empty()) break;
            }
        }
        row_end(r);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Rows of a setting
// ---------------------------------------------------------------------------------------------------------------
struct NumberFormat {
    std::string imgui;  // the printf format the value is shown with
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

// The slider: while it is dragged the value is held in `g.pending` and written every kSliderCommitInterval and when
// the drag ends, so a drag does not rewrite the file on every frame. Left / Right on the focused row move it by `step`.
void draw_slider(int idx, const Setting& s, const Value& v, const RowFrame& r) {
    const float u = g.u;
    const Slider& sl = s.slider;
    const NumberFormat fmt = number_format(sl.format);
    double value = g.pending.setting == idx ? g.pending.value : (v.known ? v.number : sl.min);
    int dir = 0;
    if (take_adjust(dir)) {
        value = round_to(std::clamp(value + static_cast<double>(dir) * sl.step, sl.min, sl.max), fmt.decimals);
        g.pending.setting = idx;
        g.pending.value = value;
    }
    const float x0 = r.x1 - th::tok::slider_w * u;
    const ImVec2 track(x0, r.top + r.h * 0.5f);
    const ImVec2 hmin(x0 - 8.0f * u, track.y - 14.0f * u), hmax(x0 + th::tok::slider_track * u + 8.0f * u, track.y + 14.0f * u);
    bool hot = false, held = false;
    hit("##slider", hmin, hmax, &hot, &held);
    if (held && r.enabled) {
        const double t = std::clamp((ImGui::GetIO().MousePos.x - x0) / (th::tok::slider_track * u), 0.0f, 1.0f);
        const double raw = sl.min + t * (sl.max - sl.min);
        const double snapped = sl.min + std::round((raw - sl.min) / sl.step) * sl.step;
        value = round_to(std::clamp(snapped, sl.min, sl.max), fmt.decimals);
        g.pending.setting = idx;
        g.pending.value = value;
    }
    th::slider(dl(), track, static_cast<float>((value - sl.min) / (sl.max - sl.min)), (hot || held) && r.enabled, r.focus, r.enabled, u);
    char shown[64];
    if (sl.percent)
        std::snprintf(shown, sizeof(shown), "%.0f%%", value * 100.0);
    else
        std::snprintf(shown, sizeof(shown), fmt.imgui.c_str(), value);
    th::text(dl(), th::regular(), th::tok::font_control * u, ImVec2(x0 + (th::tok::slider_track + 14.0f) * u, track.y - th::tok::font_control * u * 0.5f - 0.5f * u),
             text_color(r.enabled), shown);
    if (g.pending.setting == idx && (!held || ImGui::GetTime() - g.pending.committed_at > kSliderCommitInterval)) {
        write_number(s, g.pending.value);
        g.pending = Pending{};
        g.pending.committed_at = ImGui::GetTime();
    }
}

// A text field: the mouse and keyboard edit it (Enter or leaving the field writes); with a pad it is read-only. Enter
// on the focused row goes into the field.
void draw_text(int idx, const Setting& s, const Value& v, const RowFrame& r) {
    const float u = g.u;
    const bool pad = g.pad_first;  // with a pad the field is read-only: there is no keyboard to type on
    const float w = 320.0f * u, h = th::tok::control_h * u;
    ImGui::SetCursorScreenPos(ImVec2(r.x1 - w, row_mid(r, h)));
    ImGui::PushID(idx);
    ImGui::PushFont(th::regular(), th::tok::font_control * u);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(th::tok::space_lg * u, (h - th::tok::font_control * u) * 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, th::tok::radius_sm * u);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, u));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, th::vec4(th::palette().surface_raised));
    ImGui::PushStyleColor(ImGuiCol_Border, th::vec4(th::palette().border));
    ImGui::PushStyleColor(ImGuiCol_Text, th::vec4(th::palette().text));
    ImGui::SetNextItemWidth(w);
    if (ImGui::GetActiveID() != ImGui::GetID("##text")) std::snprintf(g.text_buf, sizeof(g.text_buf), "%s", v.text.c_str());
    if (take_activate() && !pad) ImGui::SetKeyboardFocusHere();
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
    if (pad) flags |= ImGuiInputTextFlags_ReadOnly;
    bool commit = ImGui::InputText("##text", g.text_buf, sizeof(g.text_buf), flags);
    commit = ImGui::IsItemDeactivatedAfterEdit() || commit;
    const ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    ImGui::PopID();
    if (r.focus) th::focus_ring(dl(), rmin, rmax, th::tok::radius_sm * u, u);
    if (commit && !pad && v.text != g.text_buf) write_text(s, g.text_buf);
}

bool is_off_label(std::string t) {
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return t == "off" || t == "no" || t == "disabled" || t == "false";
}

void draw_choices(int idx, const Setting& s, const Value& v, const RowFrame& r) {
    const std::string key = "choice" + std::to_string(idx);
    if (s.dynamic) {
        // [empty_label] + the host's list; a stored name that is not listed stays at the end and changes nothing.
        const std::vector<std::string> listed = dynamic_items(s.dynamic->list);
        std::vector<std::string> items{empty_label_of(s)};
        items.insert(items.end(), listed.begin(), listed.end());
        int index = 0;
        if (!v.dynamic.empty()) {
            const auto it = std::find(listed.begin(), listed.end(), v.dynamic);
            if (it != listed.end()) {
                index = static_cast<int>(it - listed.begin()) + 1;
            } else {
                items.push_back(v.dynamic + tr(Id::unavailable));
                index = static_cast<int>(items.size()) - 1;
            }
        }
        ctl_dropdown(r, key, items, index, [idx, listed, index](int pick) {
            if (pick == index) return;
            if (pick == 0)
                write_dynamic(setting(idx), "");
            else if (static_cast<size_t>(pick) <= listed.size())
                write_dynamic(setting(idx), listed[static_cast<size_t>(pick) - 1]);
        });
        return;
    }
    if (s.choices.empty()) return;
    if (s.style == ChoiceStyle::Toggle && s.choices.size() == 2) {
        // Which of the two choices is "on": the one that does not read as off (a Windowed / Full screen pair: the second).
        const int on_index = is_off_label(s.choices[0].label) ? 1 : is_off_label(s.choices[1].label) ? 0 : 1;
        bool on = v.choice == on_index;
        if (ctl_toggle(r, key.c_str(), on)) write_choice(s, on ? on_index : 1 - on_index);
        return;
    }
    std::vector<std::string> labels;
    for (size_t i = 0; i < s.choices.size(); ++i) labels.push_back(choice_label(s, i));
    ctl_dropdown(r, key, labels, v.choice, [idx, current = v.choice](int pick) {
        if (pick != current) write_choice(setting(idx), pick);
    });
}

void draw_setting(int idx) {
    const Setting& s = setting(idx);
    const Value& v = g.values[static_cast<size_t>(idx)];
    const bool on = g.enabled[static_cast<size_t>(idx)] != 0;
    const float u = g.u;
    ImGui::PushID(idx);
    switch (s.kind) {
        case ControlKind::Choices: {
            const bool toggle = !s.dynamic && s.style == ChoiceStyle::Toggle && s.choices.size() == 2;
            RowFrame r = row_begin(label_of(s), help_of(s), on, toggle ? th::tok::toggle_w * u : 240.0f * u);
            draw_choices(idx, s, v, r);
            row_end(r);
            if (!s.dynamic && v.choice >= 0 && static_cast<size_t>(v.choice) < s.choices.size()) {
                const std::string warning = choice_warning(s, static_cast<size_t>(v.choice));
                if (!warning.empty()) row_warning(warning);
            }
            break;
        }
        case ControlKind::Slider: {
            RowFrame r = row_begin(label_of(s), help_of(s), on, th::tok::slider_w * u);
            draw_slider(idx, s, v, r);
            row_end(r);
            break;
        }
        case ControlKind::Text: {
            RowFrame r = row_begin(label_of(s), help_of(s), on, 320.0f * u);
            draw_text(idx, s, v, r);
            row_end(r);
            break;
        }
        case ControlKind::Bindings:
            draw_bindings(idx, s, on);
            break;
    }
    ImGui::PopID();
}

// ---------------------------------------------------------------------------------------------------------------
// Rows the host fills
// ---------------------------------------------------------------------------------------------------------------
void draw_host_row(const std::string& page, const HostRow& row) {
    const float u = g.u;
    const bool on = row.enabled;
    ImGui::PushID(row.id.c_str());
    const std::string key = page + ":" + row.id;
    HostCache& cache = g.host_cache[page];
    auto event = [&](int value) {
        if (g.host) g.host->row_event(page, row.id, value);
        cache.dirty = true;
    };
    switch (row.kind) {
        case HostRow::Kind::Info: {
            const float size = th::tok::font_control * u;
            const float w = std::min(th::text_width(th::regular(), size, row.value.c_str()), 420.0f * u);
            RowFrame r = row_begin(row.label, row.help, on, w, false);
            const std::string shown = th::fit(th::regular(), size, row.value.c_str(), w);
            th::text(dl(), th::regular(), size, ImVec2(r.x1 - w, r.top + (r.h - size) * 0.5f - 0.5f * u), muted_color(on), shown.c_str());
            row_end(r);
            break;
        }
        case HostRow::Kind::Buttons: {
            float total = 0.0f;
            for (const std::string& b : row.buttons) total += th::button_width(b.c_str(), u) + th::tok::space_sm * u;
            const float size = th::tok::font_caption * u;
            const float value_w = row.value.empty() ? 0.0f : th::text_width(th::regular(), size, row.value.c_str()) + 16.0f * u;
            RowFrame r = row_begin(row.label, row.help, on, total - th::tok::space_sm * u + value_w);
            const bool here = row_focused();
            int dir = 0;
            const int count = static_cast<int>(row.buttons.size());
            if (here && take_adjust(dir) && count > 0) g.nav_col = std::clamp(g.nav_col + dir, 0, count - 1);
            const bool act = here && take_activate();
            float right = r.x1;
            for (int b = count - 1; b >= 0; --b) {
                const std::string bkey = key + ":" + std::to_string(b);
                const bool is_armed = row.confirm && armed(bkey);
                const std::string label = is_armed ? tr(Id::click_again) : row.buttons[static_cast<size_t>(b)];
                const th::ButtonStyle style = is_armed || row.danger ? th::ButtonStyle::Danger : th::ButtonStyle::Secondary;
                float w = 0.0f;
                const bool clicked = ctl_button(r, bkey.c_str(), label.c_str(), right, style, r.focus && g.nav_col == b, on, &w);
                right -= w + th::tok::space_sm * u;
                if (clicked || (act && g.nav_col == b)) {
                    if (!row.confirm || confirm_click(bkey)) event(b);
                }
            }
            if (!row.value.empty())
                th::text(dl(), th::regular(), size, ImVec2(right - value_w + 8.0f * u, r.top + (r.h - size) * 0.5f), muted_color(on), row.value.c_str());
            row_end(r);
            break;
        }
        case HostRow::Kind::Toggle: {
            RowFrame r = row_begin(row.label, row.help, on, th::tok::toggle_w * u);
            bool state = row.on;
            if (ctl_toggle(r, key.c_str(), state)) event(state ? 1 : 0);
            row_end(r);
            break;
        }
        case HostRow::Kind::Text: {
            const bool pad = g.pad_first;
            const float w = 320.0f * u, h = th::tok::control_h * u;
            RowFrame r = row_begin(row.label, row.help, on, w);
            ImGui::SetCursorScreenPos(ImVec2(r.x1 - w, row_mid(r, h)));
            std::array<char, 260>& buf = g.host_text[key];
            const ImGuiID field = ImGui::GetID("##hosttext");
            if (ImGui::GetActiveID() != field) std::snprintf(buf.data(), buf.size(), "%s", row.value.c_str());
            ImGui::PushFont(th::regular(), th::tok::font_control * u);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(th::tok::space_lg * u, (h - th::tok::font_control * u) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, th::tok::radius_sm * u);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, u));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, th::vec4(th::palette().surface_raised));
            ImGui::PushStyleColor(ImGuiCol_Border, th::vec4(th::palette().border));
            ImGui::PushStyleColor(ImGuiCol_Text, th::vec4(th::palette().text));
            ImGui::SetNextItemWidth(w);
            if (r.focus && take_activate() && !pad && on) ImGui::SetKeyboardFocusHere();
            ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
            if (pad || !on) flags |= ImGuiInputTextFlags_ReadOnly;
            bool commit = ImGui::InputTextWithHint("##hosttext", row.hint.c_str(), buf.data(), buf.size(), flags);
            commit = ImGui::IsItemDeactivatedAfterEdit() || commit;
            const ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(3);
            ImGui::PopFont();
            if (r.focus) th::focus_ring(dl(), rmin, rmax, th::tok::radius_sm * u, u);
            row_end(r);
            if (commit && on && !pad && row.value != buf.data() && g.host) {
                g.host->row_text(page, row.id, buf.data());
                cache.dirty = true;
            }
            break;
        }
        case HostRow::Kind::Choice: {
            RowFrame r = row_begin(row.label, row.help, on, 240.0f * u);
            ctl_dropdown(r, key, row.items, row.index, [event, current = row.index](int pick) {
                if (pick != current) event(pick);
            });
            row_end(r);
            break;
        }
    }
    ImGui::PopID();
}

void draw_host_sections(const std::string& page, bool first) {
    for (const HostSection& section : host_sections(page)) {
        if (section.first != first) continue;
        if (section.rows.empty()) {
            if (!section.title.empty()) {
                if (g_card.sections > 0) g_card.y_page += 18.0f * g.u;
                th::text(dl(), th::semibold(), th::tok::font_control * g.u, ImVec2(g_card.x0, g_card.y_page), text_color(), section.title.c_str());
                g_card.y_page += 18.0f * g.u;
                ++g_card.sections;
            }
            if (!section.note.empty()) section_note(section.note);
            continue;
        }
        section_begin(section.title);
        for (const HostRow& row : section.rows) draw_host_row(page, row);
        section_end();
        if (!section.note.empty()) section_note(section.note);
    }
}

// The save-state rows the overlay owns: shown on the quick-saves page when the host supports `capability::states`.
int state_slot() {
    const std::optional<std::string> v = g.instance->raw("main", "emulation/state_slot");
    const int slot = v ? std::atoi(unquote(*v).c_str()) : 1;
    return std::clamp(slot, 1, 4);
}

void state_action(bool save, int slot) {
    if (!g.host) return;
    const StateResult r = save ? g.host->save_state(slot, str::language()) : g.host->load_state(slot, str::language());
    g.error.clear();
    g.notice.clear();
    (r.ok ? g.notice : g.error) = !r.message.empty() ? r.message : r.ok ? std::string() : std::string(tr(Id::state_failed));
    g.states.at = -1e9;  // the slot's date changed
}

void draw_state_actions() {
    if (!g.host || !g.host->supports(capability::states)) return;
    const int slot = state_slot();
    const double now = ImGui::GetTime();
    if (g.states.slot != slot || now - g.states.at > kHostRefresh) {
        g.states.info = g.host->state_info(slot, str::language());
        g.states.slot = slot;
        g.states.at = now;
    }
    const StateSlot& info = g.states.info;
    const std::string status = info.used ? info.when : std::string(tr(Id::slot_empty));
    char save_help[256], load_help[256];
    std::snprintf(save_help, sizeof(save_help), tr(Id::save_state_help), slot, status.c_str());
    std::snprintf(load_help, sizeof(load_help), tr(Id::load_state_help), slot, status.c_str());
    const float u = g.u;
    section_begin(tr(Id::states_section));
    for (const bool save : {true, false}) {
        const char* label = tr(save ? Id::do_save : Id::do_load);
        const bool on = save || info.used;
        const std::string key = save ? "state:save" : "state:load";
        const bool overwrite = save && info.used;  // the second click confirms an overwrite
        const bool is_armed = overwrite && armed(key);
        const std::string shown = is_armed ? std::string(tr(Id::click_again)) : std::string(label);
        RowFrame r = row_begin(tr(save ? Id::save_state : Id::load_state), save ? save_help : load_help, on, th::button_width(shown.c_str(), u));
        const bool act = row_focused() && take_activate();
        const bool clicked = ctl_button(r, key.c_str(), shown.c_str(), r.x1, is_armed ? th::ButtonStyle::Danger : th::ButtonStyle::Secondary, r.focus, on);
        if ((clicked || act) && on && (!overwrite || confirm_click(key))) state_action(save, slot);
        row_end(r);
    }
    section_end();
}

// ---------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------
// A line of plain text in a card.
void row_text(const std::string& text, bool muted = false) {
    const float u = g.u;
    const float size = th::tok::font_control * u, wrap = g_card.x1 - g_card.x0 - 2.0f * th::tok::space_lg * u;
    const float h = th::wrapped_height(th::regular(), size, text.c_str(), wrap);
    RowFrame r;
    r.x0 = g_card.x0 + th::tok::space_lg * u;
    r.x1 = g_card.x1 - th::tok::space_lg * u;
    r.top = g_card.y;
    r.h = h + 20.0f * u;
    if (g_card.rows > 0) th::divider(dl(), r.x0, r.x1, r.top, u);
    th::text_wrapped(dl(), th::regular(), size, ImVec2(r.x0, r.top + 10.0f * u), muted ? muted_color() : text_color(), text.c_str(), wrap);
    g_row = RowState{};
    row_end(r);
}

// A line of text in the warning colour, under the row it is about.
void row_warning(const std::string& text) {
    const float u = g.u;
    const float size = th::tok::font_caption * u, wrap = g_card.x1 - g_card.x0 - 2.0f * th::tok::space_lg * u;
    const float h = th::wrapped_height(th::regular(), size, text.c_str(), wrap);
    RowFrame r;
    r.x0 = g_card.x0 + th::tok::space_lg * u;
    r.x1 = g_card.x1 - th::tok::space_lg * u;
    r.top = g_card.y;
    r.h = h + 16.0f * u;
    th::text_wrapped(dl(), th::regular(), size, ImVec2(r.x0, r.top + 4.0f * u), th::u32(th::palette().warning), text.c_str(), wrap);
    g_row = RowState{};
    row_end(r);
}

void page_settings(const Page& page) {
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
    // The settings of one group go together, the groups in the order they first appear (the fragments of a manifest interleave them). A setting with no
    // group is alone in its own.
    {
        const auto key = [](int i) { return !group_of(setting(i)).empty() ? group_of(setting(i)) : "\x01" + std::to_string(i); };
        std::vector<std::string> firsts;
        for (const int i : order)
            if (std::find(firsts.begin(), firsts.end(), key(i)) == firsts.end()) firsts.push_back(key(i));
        const auto rank = [&](int i) { return std::find(firsts.begin(), firsts.end(), key(i)) - firsts.begin(); };
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return rank(a) < rank(b); });
    }
    // A section is a run of settings of the same group; bindings are always a section of their own, except those with a device `icon`: the ones of a group
    // are one section, one row a control with the inputs of each device side by side.
    std::string group;
    bool open = false, prev_bindings = false;
    for (size_t oi = 0; oi < order.size(); ++oi) {
        const int idx = order[oi];
        const Setting& s = setting(idx);
        const bool bindings = s.kind == ControlKind::Bindings;
        if (bindings && !s.icon.empty() && !group_of(s).empty()) {
            std::vector<int> members{idx};
            while (oi + 1 < order.size() && setting(order[oi + 1]).kind == ControlKind::Bindings && !setting(order[oi + 1]).icon.empty() &&
                   group_of(setting(order[oi + 1])) == group_of(s))
                members.push_back(order[++oi]);
            if (open) section_end();
            section_begin(group_of(s));
            ImGui::PushID(idx);
            draw_merged_bindings(members, g.enabled[static_cast<size_t>(idx)] != 0);
            ImGui::PopID();
            section_end();
            section_note(tr(Id::bindings_hint));
            open = false;
            prev_bindings = true;
            continue;
        }
        if (!open || group_of(s) != group || bindings || prev_bindings) {
            if (open) section_end();
            section_begin(!group_of(s).empty() ? group_of(s) : (bindings ? label_of(s) : std::string()));
            open = true;
            group = group_of(s);
        }
        prev_bindings = bindings;
        draw_setting(idx);
    }
    if (open) section_end();
}

void help_keys() {
    section_begin(tr(Id::keys_section));
    char open_text[256];
    std::snprintf(open_text, sizeof(open_text), tr(Id::help_open), g.toggle_name.c_str());
    row_text(open_text);
    row_text(tr(Id::help_nav));
    section_end();
}

void help_files() {
    section_begin(tr(Id::files_section));
    if (g.help_files.empty()) {
        row_text(tr(Id::no_files), true);
    } else {
        for (const std::string& path : g.help_files) row_text(path, true);
    }
    section_end();
    section_note(tr(Id::files_note));
}

// Restart and Quit as pages, so that LB / RB and the pad reach them: one row whose button opens the dialog.
void page_confirm(Modal modal) {
    const bool restart = modal == Modal::Restart;
    const float u = g.u;
    section_begin("");
    const char* label = tr(restart ? Id::restart : Id::quit);
    RowFrame r = row_begin(tr(restart ? Id::restart_title : Id::quit_title), tr(restart ? Id::restart_body : Id::quit_body), true,
                           th::button_width(label, u));
    if (ctl_button(r, "##confirm", label, r.x1, restart ? th::ButtonStyle::Primary : th::ButtonStyle::Danger, r.focus, true) || take_activate()) {
        g.modal = modal;
        g.modal_focus = 0;
        g.modal_opened_frame = ImGui::GetFrameCount();
    }
    row_end(r);
    section_end();
}

std::string page_title(const Page& p) {
    if (p.kind == Page::Restart) return tr(Id::restart);
    if (p.kind == Page::Quit) return tr(Id::quit);
    return tr(p.def->title);
}

// A page of nothing but what is not there: the settings and the host's sections of this page, in this order.
void draw_page(int index) {
    Page& page = g.pages[static_cast<size_t>(index)];
    g_row = RowState{};
    g.row_counter = 0;
    if (g.nav_page != index) {  // a new page starts on its first row
        g.nav_page = index;
        g.nav_row = 0;
        g.nav_col = 0;
    }
    struct Closer {
        ~Closer() {
            g.row_count_prev = g.row_counter;
            g.nav_adjust = 0;  // what no row took is dropped
            g.nav_activate = false;
            g.scroll_pending = false;
        }
    } closer;
    if (page.kind != Page::Normal) {
        page_confirm(page.kind == Page::Restart ? Modal::Restart : Modal::Quit);
        return;
    }
    const std::string id = page.def->id;
    if (id == "help") help_keys();
    draw_host_sections(id, true);
    if (id == "quick-saves") draw_state_actions();
    page_settings(page);
    draw_host_sections(id, false);
    if (id == "help") help_files();
    if (g_card.sections == 0) section_note(tr(Id::nothing_here));
}

// ---------------------------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------------------------
// The keys that move the focus are taken for the overlay: Up / Down go from row to row, Left / Right change the value,
// A / Enter / Space act. Pad: D-pad or left stick, A, B to go back. They repeat while held. While a text field is
// edited the keys are its own.
void read_input() {
    g.in = Input{};
    g.nav_adjust = 0;
    g.nav_activate = false;
    g.scroll_delta = 0;
    if (g.cap.active || g.pad_hold || ImGui::GetIO().WantTextInput) return;  // the next key or button belongs to the capture / the field; or to a pad button still held
    constexpr ImGuiKey kKeys[] = {ImGuiKey_UpArrow,        ImGuiKey_DownArrow,         ImGuiKey_LeftArrow,         ImGuiKey_RightArrow,
                                  ImGuiKey_Enter,          ImGuiKey_KeypadEnter,       ImGuiKey_Space,             ImGuiKey_GamepadDpadUp,
                                  ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft,  ImGuiKey_GamepadDpadRight,  ImGuiKey_GamepadLStickUp,
                                  ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_GamepadFaceDown};
    for (const ImGuiKey k : kKeys) ImGui::SetKeyOwner(k, kNavOwner, ImGuiInputFlags_LockThisFrame);
    auto repeat = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, kNavOwner); };
    auto once = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_None, kNavOwner); };
    g.in.up = repeat(ImGuiKey_UpArrow) || repeat(ImGuiKey_GamepadDpadUp) || repeat(ImGuiKey_GamepadLStickUp);
    g.in.down = repeat(ImGuiKey_DownArrow) || repeat(ImGuiKey_GamepadDpadDown) || repeat(ImGuiKey_GamepadLStickDown);
    g.in.left = repeat(ImGuiKey_LeftArrow) || repeat(ImGuiKey_GamepadDpadLeft) || repeat(ImGuiKey_GamepadLStickLeft);
    g.in.right = repeat(ImGuiKey_RightArrow) || repeat(ImGuiKey_GamepadDpadRight) || repeat(ImGuiKey_GamepadLStickRight);
    g.in.activate = once(ImGuiKey_Enter) || once(ImGuiKey_KeypadEnter) || once(ImGuiKey_Space) || once(ImGuiKey_GamepadFaceDown);
    g.in.back = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (g.in.up || g.in.down || g.in.left || g.in.right || g.in.activate) g.nav_visible = true;
}

// Distributes the frame's input: the dialog and the menu first (they are modal), else the page's rows.
void route_input() {
    const Input& in = g.in;
    if (g.modal != Modal::None) {
        if (in.left != in.right) g.modal_focus = in.right ? 1 : 0;
        return;
    }
    if (g.menu.open) {
        const int count = static_cast<int>(g.menu.items.size());
        if (count > 0 && in.up != in.down) g.menu.hot = (g.menu.hot + count + (in.down ? 1 : -1)) % count;
        return;
    }
    const int rows = g.row_count_prev;
    if (rows > 0) {
        if (in.up != in.down) {
            g.nav_row = (g.nav_row + rows + (in.down ? 1 : -1)) % rows;  // past the last row comes the first
            g.nav_col = 0;
            g.scroll_pending = true;
        }
    } else {
        g.scroll_delta = (in.down ? 1 : 0) - (in.up ? 1 : 0);  // a page without rows scrolls
    }
    if (in.left != in.right) g.nav_adjust = in.right ? 1 : -1;
    g.nav_activate = in.activate;
}

// ---------------------------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------------------------
void close_menu() { g.menu.open = false; }

void select_page(int index) {
    if (index < 0 || index >= static_cast<int>(g.pages.size()) || index == g.page) return;
    g.page = index;
    g.notice.clear();
    close_menu();
    if (g.cap.active) cancel_capture();
    flush_pending();
    g.nav_row = 0;
    g.nav_col = 0;
    g.nav_page = -1;
}

void set_visible_impl(bool visible);

// A setting is shown only when the host has every capability the manifest's `requires` lists.
bool supported(const Setting& s) {
    return std::all_of(s.needs.begin(), s.needs.end(), [](const std::string& c) { return g.host && g.host->supports(c); });
}

// The pages that exist: those with a setting of the manifest or a host that fills them, the Help page, Restart (when
// the program can) and Quit.
void build_pages() {
    std::string current;
    if (g.page >= 0 && g.page < static_cast<int>(g.pages.size())) {
        const Page& p = g.pages[static_cast<size_t>(g.page)];
        current = p.kind == Page::Restart ? "#restart" : p.kind == Page::Quit ? "#quit" : p.def->id;
    }
    const Manifest& m = g.instance->manifest();
    const std::vector<std::string> from_host = g.host ? g.host->pages() : std::vector<std::string>{};
    g.pages.clear();
    for (const PageDef& def : kPageDefs) {
        Page page;
        page.def = &def;
        for (size_t i = 0; i < m.settings.size(); ++i) {
            const Setting& s = m.settings[i];
            if (s.config != "args" && page_of(s) == def.id && supported(s)) page.settings.push_back(static_cast<int>(i));
        }
        const bool hosted = std::find(from_host.begin(), from_host.end(), def.id) != from_host.end() ||
                            (std::string(def.id) == "quick-saves" && g.host && g.host->supports(capability::states));
        if (!page.settings.empty() || hosted || std::string(def.id) == "help") g.pages.push_back(std::move(page));
    }
    if (g.host && g.host->can_restart()) {
        Page p;
        p.kind = Page::Restart;
        g.pages.push_back(std::move(p));
    }
    Page quit;
    quit.kind = Page::Quit;
    g.pages.push_back(std::move(quit));
    // Back to the page that was shown, if it still exists.
    g.page = 0;
    for (size_t i = 0; i < g.pages.size(); ++i) {
        const Page& p = g.pages[i];
        const std::string id = p.kind == Page::Restart ? "#restart" : p.kind == Page::Quit ? "#quit" : p.def->id;
        if (id == current) g.page = static_cast<int>(i);
    }
}

void set_visible_impl(bool visible) {
    if (!g.inited || visible == g.visible) return;
    g.visible = visible;
    if (g.host) g.host->set_suspended(visible);
    g.notice.clear();
    update_paused();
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
        g.nav_page = -1;
        g.nav_visible = true;
        g.lists.clear();
        g.lists_at = ImGui::GetTime();
        g.host_cache.clear();
        g.pad_first = g.host && !g.host->list("gamepads").empty();  // a pad is plugged in: its bindings come first
        g.error.clear();
        g.modal = Modal::None;
        g.menu.open = false;
        build_pages();
    } else {
        cancel_capture();
        flush_pending();
        g.armed_until = 0.0;
        g.menu.open = false;
        g.modal = Modal::None;
        if (!g.cursor_was_visible) SDL_HideCursor();
    }
}

struct Geometry {
    ImVec2 panel_min, panel_max;
    ImVec2 side_min;     // the first nav item's column
    ImVec2 scroll_min, scroll_max;
    float content_x = 0, content_w = 0;
};

Geometry geometry(ImVec2 display) {
    const float u = g.u;
    Geometry geo;
    const float w = th::tok::panel_w * u, h = th::tok::panel_h * u;
    geo.panel_min = ImVec2(std::floor((display.x - w) * 0.5f), std::floor((display.y - h) * 0.5f));
    geo.panel_max = ImVec2(geo.panel_min.x + w, geo.panel_min.y + h);
    geo.content_x = geo.panel_min.x + (th::tok::sidebar_w + th::tok::space_3xl) * u;
    geo.content_w = (th::tok::panel_w - th::tok::sidebar_w - 2.0f * th::tok::space_3xl) * u;
    geo.scroll_min = ImVec2(geo.content_x, geo.panel_min.y + 80.0f * u);
    geo.scroll_max = ImVec2(geo.content_x + geo.content_w, geo.panel_min.y + 848.0f * u);
    return geo;
}

// The navigation on the left: the title, the groups with their pages, Restart and Quit at the foot. The pages scroll (wheel, or drag the bar) when the window is
// too short to show them all; the title and the foot stay.
void draw_sidebar(const Geometry& geo) {
    const float u = g.u;
    const float x = geo.panel_min.x + 20.0f * u, w = (th::tok::sidebar_w - 40.0f) * u;
    const float y0 = geo.panel_min.y + 28.0f * u;
    th::overline(dl(), th::semibold(), 14.0f * u, ImVec2(x, y0), muted_color(), tr(Id::title), 0.6f * u);
    const Group order[] = {Group::Display, Group::Controls, Group::Data, Group::Extras, Group::None};
    const Id titles[] = {Id::group_display, Id::group_controls, Id::group_data, Id::group_extras, Id::title};
    const float item_h = th::tok::nav_item_h * u;
    const float list_top = y0 + 28.0f * u;
    int foot = 0;
    for (const Page& p : g.pages) foot += p.kind == Page::Normal ? 0 : 1;
    const float foot_top = geo.panel_max.y - 20.0f * u - float(foot) * (item_h + 2.0f * u) + 2.0f * u;
    const float list_bottom = foot_top - 8.0f * u;

    // Height of the list, to know how far it scrolls.
    float height = 0.0f;
    {
        bool first = true;
        for (size_t gi = 0; gi < 5; ++gi) {
            int n = 0;
            for (const Page& p : g.pages) n += (p.kind == Page::Normal && p.def->group == order[gi]) ? 1 : 0;
            if (n == 0) continue;
            height += order[gi] != Group::None ? (first ? 0.0f : 8.0f * u) + 22.0f * u : 8.0f * u;
            first = false;
            height += float(n) * (item_h + 2.0f * u);
        }
    }
    const float visible = std::max(1.0f, list_bottom - list_top);
    const float max_scroll = std::max(0.0f, height - visible);
    const ImGuiIO& io = ImGui::GetIO();
    const bool over_list = !page_blocked() && ImGui::IsMouseHoveringRect(ImVec2(geo.panel_min.x, list_top), ImVec2(geo.panel_min.x + th::tok::sidebar_w * u, list_bottom), false);
    if (over_list && io.MouseWheel != 0.0f) g.side_scroll -= io.MouseWheel * 48.0f * u;
    g.side_scroll = std::clamp(g.side_scroll, 0.0f, max_scroll);

    dl()->PushClipRect(ImVec2(geo.panel_min.x, list_top), ImVec2(geo.panel_min.x + th::tok::sidebar_w * u, list_bottom), true);
    float y = list_top - g.side_scroll;
    bool first = true;
    for (size_t gi = 0; gi < 5; ++gi) {
        bool any = false;
        for (const Page& p : g.pages) any = any || (p.kind == Page::Normal && p.def->group == order[gi]);
        if (!any) continue;
        if (order[gi] != Group::None) {
            if (!first) y += 8.0f * u;
            th::overline(dl(), th::semibold(), th::tok::font_overline * u, ImVec2(x, y + 2.0f * u), muted_color(), tr(titles[gi]), 0.8f * u);
            y += 22.0f * u;
        } else {
            y += 8.0f * u;
        }
        first = false;
        for (size_t i = 0; i < g.pages.size(); ++i) {
            const Page& p = g.pages[i];
            if (p.kind != Page::Normal || p.def->group != order[gi]) continue;
            bool hot = false;
            const ImVec2 min(x, y), max(x + w, y + item_h);
            // Only the part of the item inside the list answers the mouse.
            const ImVec2 hmin(min.x, std::max(min.y, list_top)), hmax(max.x, std::min(max.y, list_bottom));
            if (hmax.y - hmin.y > 4.0f * u) {
                const std::string id = std::string("nav:") + p.def->id;
                if (hit(id.c_str(), hmin, hmax, &hot)) select_page(static_cast<int>(i));
            }
            th::nav_item(dl(), min, max, p.def->icon, tr(p.def->title), g.page == static_cast<int>(i), hot, false, false, u);
            y += item_h + 2.0f * u;
        }
    }
    dl()->PopClipRect();
    if (max_scroll > 0.0f) {
        // A thin bar at the right of the list; dragging it scrolls.
        const ImVec2 tmin(geo.panel_min.x + (th::tok::sidebar_w - 10.0f) * u, list_top), tmax(tmin.x + th::tok::scrollbar_w * u, list_bottom);
        const float size01 = visible / height, start01 = g.side_scroll / height;
        th::scrollbar(dl(), tmin, tmax, start01, size01, u);
        bool held = false;
        hit("nav:scroll", ImVec2(tmin.x - 4.0f * u, tmin.y), ImVec2(tmax.x + 4.0f * u, tmax.y), nullptr, &held);
        if (held) g.side_scroll = std::clamp((io.MousePos.y - list_top) / visible * height - visible * 0.5f, 0.0f, max_scroll);
    }

    // Restart and Quit, from the bottom of the panel up.
    float by = geo.panel_max.y - 20.0f * u - item_h;
    for (size_t k = g.pages.size(); k-- > 0;) {
        const Page& p = g.pages[k];
        if (p.kind == Page::Normal) continue;
        const bool restart = p.kind == Page::Restart;
        bool hot = false;
        const ImVec2 min(x, by), max(x + w, by + item_h);
        if (hit(restart ? "nav:restart" : "nav:quit", min, max, &hot)) {
            g.modal = restart ? Modal::Restart : Modal::Quit;
            g.modal_focus = 0;
            g.modal_opened_frame = ImGui::GetFrameCount();
        }
        th::nav_item(dl(), min, max, restart ? th::Icon::Restart : th::Icon::Exit, tr(restart ? Id::restart : Id::quit),
                     g.page == static_cast<int>(k), hot, false, !restart, u);
        by -= item_h + 2.0f * u;
    }
}

// The dropdown menu: drawn last, above the page; the mouse picks, Up / Down / A pick too, a click elsewhere closes it.
void draw_menu(ImVec2 display) {
    if (!g.menu.open) return;
    const bool fresh = g.menu_opened_frame == ImGui::GetFrameCount();  // the click that opened it is not a click in it
    const float u = g.u;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const float item_h = 36.0f * u, pad = 6.0f * u;
    const int count = static_cast<int>(g.menu.items.size());
    constexpr int kMaxShown = 9;
    const int shown = std::min(count, kMaxShown);
    float width = g.menu.max.x - g.menu.min.x;
    for (const std::string& item : g.menu.items) width = std::max(width, th::text_width(th::regular(), th::tok::font_control * u, item.c_str()) + 48.0f * u);
    width = std::min(width, 520.0f * u);
    const float height = float(shown) * item_h + 2.0f * pad;
    float x = std::min(g.menu.min.x, display.x - width - 8.0f * u), y = g.menu.max.y + 4.0f * u;
    if (y + height > display.y - 8.0f * u) y = g.menu.min.y - 4.0f * u - height;  // not enough room below: open upwards
    x = std::max(x, 8.0f * u);
    const ImVec2 min(x, y), max(x + width, y + height);
    // Keep the highlighted option in the window of options shown; the wheel scrolls it.
    if (g.menu.hot < g.menu.top) g.menu.top = g.menu.hot;
    if (g.menu.hot >= g.menu.top + shown) g.menu.top = g.menu.hot - shown + 1;
    if (io.MouseWheel != 0.0f && ImGui::IsMouseHoveringRect(min, max, false)) g.menu.top -= static_cast<int>(io.MouseWheel > 0 ? 1 : -1);
    g.menu.top = std::clamp(g.menu.top, 0, std::max(0, count - shown));
    th::dropdown_menu(fg, min, max, u);
    int picked = -1;
    for (int k = 0; k < shown; ++k) {
        const int i = g.menu.top + k;
        const ImVec2 omin(min.x + pad, min.y + pad + float(k) * item_h), omax(max.x - pad, omin.y + item_h);
        const bool over = ImGui::IsMouseHoveringRect(omin, omax, false);
        if (over && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) g.menu.hot = i;
        th::dropdown_option(fg, omin, omax, g.menu.items[static_cast<size_t>(i)].c_str(), i == g.menu.current, i == g.menu.hot, u);
        if (over && !fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) picked = i;
    }
    if (g.in.activate && picked < 0 && !fresh) picked = g.menu.hot;
    if (picked < 0 && !fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false) && !ImGui::IsMouseHoveringRect(min, max, false) &&
        !ImGui::IsMouseHoveringRect(g.menu.min, g.menu.max, false))
        g.menu.open = false;
    if (picked >= 0) {
        std::function<void(int)> pick = std::move(g.menu.pick);
        g.menu.open = false;
        if (pick) pick(picked);
    }
}

// The confirmation dialog (Restart, Quit): a veil over the page and a box in the middle.
void draw_dialog(ImVec2 display) {
    if (g.modal == Modal::None) return;
    const bool fresh = g.modal_opened_frame == ImGui::GetFrameCount();  // the click or key that opened it is not one in it
    const float u = g.u;
    const bool restart = g.modal == Modal::Restart;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    fg->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, 153));
    const float w = 520.0f * u;
    const std::string body = tr(restart ? Id::restart_body : Id::quit_body);
    const float body_h = th::wrapped_height(th::regular(), th::tok::font_body * u, body.c_str(), w - 64.0f * u);
    const float h = (32.0f + 48.0f + 16.0f + 30.0f + 12.0f) * u + body_h + (24.0f + 44.0f + 32.0f) * u;
    const ImVec2 min(std::floor((display.x - w) * 0.5f), std::floor((display.y - h) * 0.5f)), max(min.x + w, min.y + h);
    th::shadow(fg, min, max, th::tok::radius_lg * u, u);
    fg->AddRectFilled(min, max, th::u32(th::palette().bg), th::tok::radius_lg * u);
    fg->AddRect(min, max, th::u32(th::palette().border), th::tok::radius_lg * u, 0, std::max(1.0f, u));
    const float x = min.x + 32.0f * u;
    float y = min.y + 32.0f * u;
    const ImVec2 ic(x + 24.0f * u, y + 24.0f * u);
    fg->AddCircleFilled(ic, 24.0f * u, th::u32(restart ? th::palette().accent_selected : th::palette().danger_bg));
    th::icon(fg, restart ? th::Icon::Restart : th::Icon::Exit, ic, 22.0f * u, th::u32(restart ? th::palette().accent : th::palette().danger));
    y += 48.0f * u + 16.0f * u;
    th::text(fg, th::semibold(), th::tok::font_dialog_title * u, ImVec2(x, y), text_color(), tr(restart ? Id::restart_title : Id::quit_title));
    y += 30.0f * u + 12.0f * u;
    th::text_wrapped(fg, th::regular(), th::tok::font_body * u, ImVec2(x, y), muted_color(), body.c_str(), w - 64.0f * u);
    y += body_h + 24.0f * u;
    // Buttons, right-aligned: Cancel, then the confirm button.
    const char* labels[2] = {tr(Id::cancel), tr(restart ? Id::restart : Id::quit)};
    const float bh = 44.0f * u;
    float right = max.x - 32.0f * u;
    int clicked = -1;
    for (int b = 1; b >= 0; --b) {
        const float bw = th::button_width(labels[b], u);
        const ImVec2 bmin(right - bw, y), bmax(right, y + bh);
        const bool over = ImGui::IsMouseHoveringRect(bmin, bmax, false);
        const th::ButtonStyle style = b == 0 ? th::ButtonStyle::Secondary : (restart ? th::ButtonStyle::Primary : th::ButtonStyle::Danger);
        th::button(fg, bmin, bmax, labels[b], style, over, g.nav_visible && g.modal_focus == b, true, u);
        if (over && !fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) clicked = b;
        right = bmin.x - 12.0f * u;
    }
    if (g.in.activate && !fresh) clicked = g.modal_focus;
    if (clicked < 0 && !fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false) && !ImGui::IsMouseHoveringRect(min, max, false)) clicked = 0;
    if (clicked < 0) return;
    const Modal which = g.modal;
    g.modal = Modal::None;
    if (clicked == 1) {
        if (which == Modal::Restart) {
            if (g.host) g.host->restart();
            set_visible_impl(false);
        } else {
            if (g.host) g.host->quit();
            g.quit = true;
        }
    }
}

void draw_panel() {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    const float u = g.u;

    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, 128));  // the scrim

    if (ImGui::GetTime() - g.lists_at > kListRefresh) {
        g.lists.clear();
        g.lists_at = ImGui::GetTime();
    }

    // Capture first, so that a pad button that ended a capture this frame cannot also close the panel below.
    const bool capture_was_active = g.cap.active;
    poll_capture();
    read_input();
    if (g.menu.open && g.modal != Modal::None) g.menu.open = false;

    const bool editing = io.WantTextInput;  // a text field is being edited: Esc and Page Up / Down are its own
    if (!capture_was_active && !g.cap.active && !editing) {
        if (g.in.back) {
            if (g.modal != Modal::None) g.modal = Modal::None;
            else if (g.menu.open) g.menu.open = false;
            else {
                set_visible_impl(false);
                return;
            }
            g.in.back = false;
        } else if (g.modal == Modal::None && !g.menu.open) {
            // Page Up / Page Down and LB / RB switch pages.
            int step = 0;
            const int count = static_cast<int>(g.pages.size());
            if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) step = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) step = -1;
            if (step != 0) {
                select_page((g.page + step + count) % count);
                g.nav_visible = true;
            }
        }
    }
    route_input();

    const Geometry geo = geometry(display);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(display);
    if (g.just_opened) {
        ImGui::SetNextWindowFocus();
        g.just_opened = false;
    }
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool begun = ImGui::Begin("##torecomp_overlay", nullptr, flags);
    ImGui::PopStyleVar(2);
    if (begun) {
        const bool blocked = g.modal != Modal::None;
        if (blocked) ImGui::BeginDisabled();
        th::panel(dl(), geo.panel_min, geo.panel_max, u);
        draw_sidebar(geo);

        // Header: the page's title and how to close.
        const Page& page = g.pages[static_cast<size_t>(g.page)];
        th::text(dl(), th::semibold(), th::tok::font_page_title * u, ImVec2(geo.content_x, geo.panel_min.y + 28.0f * u), text_color(), page_title(page).c_str());
        const float cs = th::tok::font_caption * u;
        char hint[96];
        std::snprintf(hint, sizeof(hint), tr(Id::close_hint), g.toggle_name.c_str());
        const float cw = th::text_width(th::regular(), cs, hint);
        th::text(dl(), th::regular(), cs, ImVec2(geo.content_x + geo.content_w - cw, geo.panel_min.y + 43.0f * u), muted_color(), hint);

        // The page: a scroll area of sections.
        if (g.last_page != g.page) {
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
            g.last_page = g.page;
        }
        ImGui::SetCursorScreenPos(geo.scroll_min);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        const ImGuiWindowFlags child_flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
        const bool child = ImGui::BeginChild("##page", ImVec2(geo.content_w, geo.scroll_max.y - geo.scroll_min.y), ImGuiChildFlags_None, child_flags);
        ImGui::PopStyleVar(2);
        if (child) {
            if (blocked) ImGui::BeginDisabled();
            if (g.scroll_delta != 0 && g.row_count_prev == 0) ImGui::SetScrollY(ImGui::GetScrollY() + float(g.scroll_delta) * 48.0f * u);
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            g_card = CardState{};
            g_card.x0 = origin.x;
            g_card.x1 = origin.x + geo.content_w;
            g_card.y_page = origin.y;
            ImGui::PushFont(th::regular(), th::tok::font_control * u);
            draw_page(g.page);
            ImGui::PopFont();
            const float end_y = g_card.y_page + 24.0f * u;
            ImGui::SetCursorScreenPos(origin);
            ImGui::Dummy(ImVec2(geo.content_w, end_y - origin.y));
            g.scroll_y = ImGui::GetScrollY();
            g.scroll_max = ImGui::GetScrollMaxY();
            if (blocked) ImGui::EndDisabled();
        }
        ImGui::EndChild();
        if (blocked) ImGui::EndDisabled();

        // The scrollbar, only when the page is longer than the area.
        if (g.scroll_max > 1.0f) {
            const float visible = geo.scroll_max.y - geo.scroll_min.y, total = visible + g.scroll_max;
            const ImVec2 tmin(geo.scroll_max.x + 12.0f * u, geo.scroll_min.y), tmax(tmin.x + th::tok::scrollbar_w * u, geo.scroll_max.y);
            th::scrollbar(ImGui::GetForegroundDrawList(), tmin, tmax, g.scroll_y / total, visible / total, u);
        }
        if (!g.error.empty() || !g.notice.empty()) {
            const float eh = 40.0f * u;
            th::note(ImGui::GetForegroundDrawList(), ImVec2(geo.scroll_min.x, geo.scroll_max.y - eh - 8.0f * u), ImVec2(geo.scroll_max.x, geo.scroll_max.y - 8.0f * u),
                     (!g.error.empty() ? g.error : g.notice).c_str(), !g.error.empty(), u);
        }
    }
    ImGui::End();
    draw_menu(display);
    draw_dialog(display);
}

// The ring's frames, oldest first: `count` of them (at most the ring's size).
size_t ring_count() { return std::min(g.frames, g.frame_times.size()); }
float ring_at(size_t age_from_oldest, size_t count) {
    const size_t newest = g.frames - 1;
    return g.frame_times[(newest - (count - 1 - age_from_oldest)) % g.frame_times.size()];
}

// The lowest frame rates of the ring and the host's figures, four times a second.
void refresh_detailed_stats() {
    const double now = ImGui::GetTime();
    if (g.stats_at >= 0.0 && now - g.stats_at < 0.25) return;
    g.stats_at = now;
    g.host_stats = HostStats{};
    g.host_stats_ok = g.host && g.host->stats(g.host_stats);
    const size_t n = ring_count();
    if (n == 0) return;
    std::vector<float> sorted(g.frame_times.begin(), g.frame_times.begin() + static_cast<std::ptrdiff_t>(n));  // the ring's order does not matter here
    std::sort(sorted.begin(), sorted.end());
    float sum = 0.0f;
    for (float t : sorted) sum += t;
    g.mean_s = sum / float(n);
    g.low1_s = sorted[std::min(n - 1, static_cast<size_t>(float(n) * 0.99f))];
    g.low01_s = sorted[std::min(n - 1, static_cast<size_t>(float(n) * 0.999f))];
    g.longest_s = sorted[n - 1];
}

// The statistics over the game: the frame rate, and in the detailed view the frame time, the graph of the last frames, the lowest frame rates and the figures
// the host gives (processor, graphics card, memory...).
double steady_now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool toast_active() { return !g.toast.empty() && steady_now() < g.toast_until; }

// A short message over the game (a state saved by its key), bottom centre.
void draw_toast() {
    const float u = g.hud_u;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float size = th::tok::font_control * u, pad = 14.0f * u;
    const float w = std::min(th::text_width(th::regular(), size, g.toast.c_str()) + 2.0f * th::tok::space_lg * u + 12.0f * u, display.x * 0.9f), h = size + 2.0f * pad;
    const ImVec2 min((display.x - w) * 0.5f, display.y - h - 28.0f * u);
    th::note(ImGui::GetForegroundDrawList(), min, ImVec2(min.x + w, min.y + h), g.toast.c_str(), g.toast_error, u);
}

void draw_stats(double fps) {
    const float u = g.hud_u;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const Palette& pal = th::palette();
    if (g.stats_mode != 2 || ring_count() == 0) {
        char line[48];
        std::snprintf(line, sizeof(line), tr(Id::fps_fmt), fps);
        const float size = th::tok::font_control * u, pad = 10.0f * u;
        const float w = th::text_width(th::semibold(), size, line);
        const ImVec2 min(8.0f * u, 8.0f * u), max(min.x + w + 2.0f * pad, min.y + size + 2.0f * pad);
        fg->AddRectFilled(min, max, th::u32(pal.bg, 0.8f), th::tok::radius_md * u);
        fg->AddRect(min, max, th::u32(pal.border), th::tok::radius_md * u, 0, std::max(1.0f, u));
        th::text(fg, th::semibold(), size, ImVec2(min.x + pad, min.y + pad), text_color(), line);
        return;
    }
    refresh_detailed_stats();
    const float big = 30.0f * u, size = th::tok::font_caption * u, pad = 12.0f * u, gap = 5.0f * u;
    const float width = 270.0f * u, inner = width - 2.0f * pad;
    const ImVec2 min(8.0f * u, 8.0f * u);
    const float x0 = min.x + pad, x1 = min.x + width - pad;
    const float row = size + gap;
    const int host_rows = g.host_stats_ok ? int(g.host_stats.rows.size()) : 0;
    const bool has_render = g.host_stats_ok && !g.host_stats.render.empty();
    const float graph_h = 38.0f * u;
    const float height = pad + big + gap + (has_render ? row : 0.0f) + graph_h + gap * 2.0f + 3.0f * row + (host_rows > 0 ? gap + float(host_rows) * (row + 3.0f * u) : 0.0f) + pad - gap;
    const ImVec2 max(min.x + width, min.y + height);
    fg->AddRectFilled(min, max, th::u32(pal.bg, 0.82f), th::tok::radius_md * u);
    fg->AddRect(min, max, th::u32(pal.border), th::tok::radius_md * u, 0, std::max(1.0f, u));

    char buf[96];
    float y = min.y + pad;
    // The rate and the frame time (the rate of the game's own frames in brackets when the pictures shown are more).
    std::snprintf(buf, sizeof(buf), "%.0f", fps);
    th::text(fg, th::semibold(), big, ImVec2(x0, y), text_color(), buf);
    float xt = x0 + th::text_width(th::semibold(), big, buf) + 6.0f * u;
    const double game = g.host_stats_ok ? g.host_stats.game_fps : 0.0;
    if (game > 0.0 && std::abs(game - fps) > 1.5)
        std::snprintf(buf, sizeof(buf), "(%.0f) %s", game, tr(Id::fps_unit));
    else
        std::snprintf(buf, sizeof(buf), "%s", tr(Id::fps_unit));
    th::text(fg, th::regular(), size, ImVec2(xt, y + big - size - 3.0f * u), muted_color(), buf);
    std::snprintf(buf, sizeof(buf), "%.1f ms", fps > 0.0 ? 1000.0 / fps : 0.0);
    th::text(fg, th::regular(), size, ImVec2(x1 - th::text_width(th::regular(), size, buf), y + big - size - 3.0f * u), muted_color(), buf);
    y += big + gap;

    if (has_render) {
        th::text(fg, th::regular(), size, ImVec2(x0, y), muted_color(), tr(Id::stats_render));
        const std::string r = th::fit(th::regular(), size, g.host_stats.render.c_str(), inner - 70.0f * u);
        th::text(fg, th::regular(), size, ImVec2(x1 - th::text_width(th::regular(), size, r.c_str()), y), text_color(), r.c_str());
        y += row;
    }

    // The graph: the last frames, oldest on the left; a frame well above the mean is in the warning colour.
    const size_t bars = std::min<size_t>(ring_count(), 120);
    const ImVec2 gmin(x0, y), gmax(x1, y + graph_h);
    fg->AddRectFilled(gmin, gmax, th::u32(pal.surface, 0.9f), 4.0f * u);
    if (bars > 0) {
        const size_t n = ring_count();
        const float ref = std::max(g.mean_s * 2.5f, 1.0f / 240.0f);
        const float bw = inner / 120.0f;
        for (size_t i = 0; i < bars; ++i) {
            const float t = ring_at(n - bars + i, n);
            const float h = std::min(t / ref, 1.0f) * (graph_h - 2.0f * u);
            const float bx = gmax.x - float(bars - i) * bw;
            fg->AddRectFilled(ImVec2(bx, gmax.y - 1.0f * u - h), ImVec2(bx + std::max(bw - 0.5f * u, 1.0f), gmax.y - 1.0f * u),
                              th::u32(t > g.mean_s * 1.5f ? pal.warning : pal.accent, 0.9f));
        }
    }
    y += graph_h + gap;
    th::divider(fg, x0, x1, y, u);
    y += gap;

    // The lowest frame rates: label, rate, frame time.
    const std::pair<Id, float> lows[] = {{Id::stats_low1, g.low1_s}, {Id::stats_low01, g.low01_s}, {Id::stats_longest, g.longest_s}};
    for (const auto& [id, t] : lows) {
        th::text(fg, th::regular(), size, ImVec2(x0, y), muted_color(), tr(id));
        std::snprintf(buf, sizeof(buf), "%.0f %s", t > 0.0f ? 1.0 / t : 0.0, tr(Id::fps_unit));
        th::text(fg, th::regular(), size, ImVec2(x0 + inner * 0.58f - th::text_width(th::regular(), size, buf), y), text_color(), buf);
        std::snprintf(buf, sizeof(buf), "%.1f ms", double(t) * 1000.0);
        th::text(fg, th::regular(), size, ImVec2(x1 - th::text_width(th::regular(), size, buf), y), text_color(), buf);
        y += row;
    }

    if (host_rows > 0) {
        y += 0.0f;
        th::divider(fg, x0, x1, y - gap * 0.5f, u);
        y += gap * 0.5f;
        for (const HostStat& s : g.host_stats.rows) {
            th::text(fg, th::regular(), size, ImVec2(x0, y), muted_color(), s.label.c_str());
            const std::string v = th::fit(th::regular(), size, s.value.c_str(), inner - th::text_width(th::regular(), size, s.label.c_str()) - 8.0f * u);
            th::text(fg, th::regular(), size, ImVec2(x1 - th::text_width(th::regular(), size, v.c_str()), y), text_color(), v.c_str());
            if (s.fraction >= 0.0f) {
                const float by = y + size + 1.0f * u;
                fg->AddRectFilled(ImVec2(x0, by), ImVec2(x1, by + 2.0f * u), th::u32(pal.border, 0.9f));
                const float f = std::min(s.fraction, 1.0f);
                fg->AddRectFilled(ImVec2(x0, by), ImVec2(x0 + inner * f, by + 2.0f * u), th::u32(f > 0.9f ? pal.warning : pal.accent));
            }
            y += row + 3.0f * u;
        }
    }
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
// Where the configuration files are, for the Help page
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

// The first path of each config that exists, else the first one.
void find_help_files(const Manifest& m, const Paths& paths) {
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
    find_help_files(manifest, options.paths);
    g.instance = std::make_unique<Instance>(std::move(manifest), options.paths);
    g.host = options.host;
    g.window = window;
    build_pages();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no .ini, no log: the overlay leaves nothing on disk
    io.LogFilename = nullptr;
    th::load_fonts(io);
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigNavCursorVisibleAuto = false;
    io.ConfigNavCursorVisibleAlways = false;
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
    g.inited = true;
    refresh_cache();
    return std::unique_ptr<Overlay>(new Overlay());
}

bool Overlay::visible() const { return g.inited && g.visible; }

void Overlay::set_visible(bool visible) { set_visible_impl(visible); }

void Overlay::notify(const std::string& message, bool error) {
    if (!g.inited) return;
    if (g.visible) {
        g.error.clear();
        g.notice.clear();
        (error ? g.error : g.notice) = message;
    } else {
        g.toast = message;
        g.toast_error = error;
        g.toast_until = steady_now() + 2.5;
    }
}

bool Overlay::paused() const { return g.inited && g.paused; }

bool Overlay::quit_requested() const { return g.quit; }

void Overlay::set_palette(const Palette& palette) { theme::set_palette(palette); }

Instance& Overlay::instance() { return *g.instance; }

bool Overlay::process_event(const SDL_Event& e) {
    if (!g.inited) return false;
    const uint32_t t = e.type;

    // The overlay's key (F1 unless the game lets the player change it) toggles it; its press and release never reach the game.
    if ((t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP) && std::find(g.toggle_keys.begin(), g.toggle_keys.end(), e.key.key) != g.toggle_keys.end()) {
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
        // (Enter on a focused button) would stay down for it; a repeat of that key must not be captured.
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
    if (!g.visible && g.stats_mode == 0 && !toast_active()) return;

    // The panel keeps the design's proportions and follows the window's height (1x at 1080 px), never below kMinScale
    // unless the window is too small to hold it; the player's `overlay/scale` multiplies it.
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 display = io.DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) display = ImVec2(float(window_w), float(window_h));
    const float follow = std::max(display.y / 1080.0f, kMinScale);
    const float fit = std::min(display.y * 0.98f / th::tok::panel_h, display.x * 0.98f / th::tok::panel_w);
    g.u = std::min(follow * g.user_scale, fit);
    g.hud_u = std::clamp(display.y / 1080.0f * g.user_scale, 0.6f, 3.0f);

    // Gamepad navigation only while the panel is open and no capture waits for a pad input; the backend must not
    // touch the mouse cursor while the overlay is closed and only draws the counter.
    // The button that ends a pad capture is still down when the capture is over: ImGui would read it as a new press on
    // the focused row and start another capture. Navigation stays off until every pad button was released.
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
    io.ConfigFlags = pad_nav ? (io.ConfigFlags | ImGuiConfigFlags_NavEnableGamepad) : (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad);
    io.ConfigFlags = g.visible ? (io.ConfigFlags & ~ImGuiConfigFlags_NoMouseCursorChange) : (io.ConfigFlags | ImGuiConfigFlags_NoMouseCursorChange);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    g.frame_times[g.frames % g.frame_times.size()] = io.DeltaTime;
    ++g.frames;
    if (g.visible) draw_panel();
    if (g.stats_mode != 0) draw_stats(game_fps);
    if (!g.visible && toast_active()) draw_toast();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

}  // namespace torecomp::overlay
