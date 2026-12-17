// SPDX-License-Identifier: MIT
// The overlay's look: the Penpot design "overlay" (pages Fondations and Composants), drawn procedurally with Dear ImGui's
// draw lists. Colours are the design's tokens (the Palette), the sizes are the design's own at 1920 x 1080 (`tok`) and
// are multiplied by the scale the overlay picks for the window. Text is Source Sans 3 (SIL OFL 1.1) in two weights; the
// icons are Lucide glyphs (ISC), so no picture, font or sound of any game is used or needed.
//
// Everything here only draws; hit tests, focus and the files are the overlay's business (overlay.cpp).
#pragma once

#include <string>
#include <vector>

#include "imgui.h"
#include "torecomp/overlay/overlay.h"

namespace torecomp::overlay::theme {

// The design's sizes at 1x (a 1920 x 1080 screen); the caller multiplies them by its scale.
namespace tok {
constexpr float panel_w = 1240, panel_h = 880, sidebar_w = 270;
constexpr float radius_sm = 6, radius_md = 8, radius_lg = 16;
constexpr float space_xs = 4, space_sm = 8, space_md = 12, space_lg = 16, space_xl = 24, space_2xl = 32, space_3xl = 40;
constexpr float control_h = 40, toggle_w = 52, toggle_h = 28, slider_w = 320, slider_track = 240, nav_item_h = 40, scrollbar_w = 6;
constexpr float font_overline = 13, font_caption = 16, font_control = 18, font_body = 19, font_dialog_title = 28, font_page_title = 34;
constexpr float row_h = 60;  // a setting row: 40 for the control, 10 above and below
}  // namespace tok

const Palette& palette();
void set_palette(const Palette& p);

// A palette colour as ImGui wants it, its alpha multiplied by `alpha`.
ImU32 u32(const float (&c)[4], float alpha = 1.0f);
ImVec4 vec4(const float (&c)[4], float alpha = 1.0f);
ImU32 mix(ImU32 a, ImU32 b, float t);  // t = 0: a, t = 1: b (colours and alpha)

// Loads the two weights into the atlas (falls back to ImGui's built-in font). Call once, after CreateContext.
void load_fonts(ImGuiIO& io);
ImFont* regular();
ImFont* semibold();

// Text at an absolute pixel size.
float text_width(ImFont* font, float size, const char* text);
void text(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* text);
// `text` wrapped at `wrap` pixels; returns its height.
float text_wrapped(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* text, float wrap);
float wrapped_height(ImFont* font, float size, const char* text, float wrap);
// Spaced capitals ("AFFICHAGE"): `text` is upper-cased (ASCII and the Latin-1 accents), `spacing` is added after each letter.
void overline(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* text, float spacing);
// `text` cut with "..." so that it fits `width`.
std::string fit(ImFont* font, float size, const char* text, float width);

enum class Icon { Monitor, FastForward, Camera, Speaker, Gamepad, Globe, Card, Save, Cube, Wand, Help, Restart, Exit, ChevronDown, Keyboard };
void icon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color);

// What the buttons look like.
enum class ButtonStyle { Secondary, Primary, Danger };

// Components (the design's Composants page). Rectangles are in pixels. `hot`: the mouse is over it; `focus`: the pad
// or keyboard cursor is on it.
void shadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float u);
void panel(ImDrawList* dl, ImVec2 min, ImVec2 max, float u);  // the sidebar half, the page half, the border and the shadow
void card(ImDrawList* dl, ImVec2 min, ImVec2 max, float u);
void divider(ImDrawList* dl, float x0, float x1, float y, float u);
void focus_ring(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float u);
void button(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* label, ButtonStyle style, bool hot, bool focus, bool enabled, float u);
float button_width(const char* label, float u);
void toggle(ImDrawList* dl, ImVec2 min, bool on, bool hot, bool focus, bool enabled, float u);  // 52 x 28 at `min`
void dropdown(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* value, bool open, bool hot, bool focus, bool enabled, float u);
void dropdown_menu(ImDrawList* dl, ImVec2 min, ImVec2 max, float u);  // the box the options sit in
void dropdown_option(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* label, bool current, bool hot, float u);
// A slider whose track starts at `track_min` (slider_track wide): fills `value01` of it. The value text is drawn by the caller.
void slider(ImDrawList* dl, ImVec2 track_min, float value01, bool hot, bool focus, bool enabled, float u);
void nav_item(ImDrawList* dl, ImVec2 min, ImVec2 max, Icon icon, const char* label, bool active, bool hot, bool focus, bool danger, float u);
void scrollbar(ImDrawList* dl, ImVec2 track_min, ImVec2 track_max, float thumb_start01, float thumb_size01, float u);
void note(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* message, bool error, float u);

}  // namespace torecomp::overlay::theme
