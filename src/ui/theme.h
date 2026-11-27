// SPDX-License-Identifier: MIT
// The overlay's look, the same for every Tales of game: the option screen of Tales of Vesperia. A brown dusk with
// drifting golden specks, no window; the title belongs to the screen (a spiral, spaced capitals, a glowing line that
// fades out to the right); every row is a bar of translucent amber between two fine light lines with a dot at each end;
// the selected row is lighter and a glowing feather points at it; a bar runs across the bottom of the screen, purple at
// the left and green at the right, with the hints. Text is white with a dark shadow in a humanist sans face (Cabin,
// SIL OFL 1.1). Everything is drawn procedurally from the Palette: no picture, font or sound of any game is used or
// needed. A game can recolour it with overlay::set_palette().
#pragma once

#include "torecomp/overlay/overlay.h"
#include "imgui.h"

namespace torecomp::overlay::theme {

const Palette& palette();
void set_palette(const Palette& p);

ImVec4 highlight();  // selection, check marks, active sliders
ImVec4 error();      // warnings
ImVec4 with_alpha(ImVec4 c, float a);

// Fills `st` with the sizes and colours of the theme (sizes at 1x; the caller scales them).
void apply(ImGuiStyle& st, float base_font_size);

// Loads the embedded font into the atlas (falls back to ImGui's built-in one). Call once, after CreateContext.
void load_font(ImGuiIO& io);

// Called once per drawn frame with the size of the window: the title, the specks and the bottom bar belong to the screen.
void begin_frame(ImVec2 display);

// Where the panel (the tabs and the rows) goes: its top left corner and size, in pixels.
struct Layout {
    ImVec2 pos, size;
};
Layout layout(ImVec2 display, float font_size);

// The brown dusk behind everything, with its specks.
void draw_backdrop(ImDrawList* dl, ImVec2 display);
// The panel's mark: a dot at each corner of the block of rows. `unit` is the font size divided by 17.
void draw_panel_frame(ImDrawList* dl, ImVec2 min, ImVec2 max, float unit);
// The title at the top left of the screen. Returns the y (screen) below its line.
float draw_title(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* title, float unit);
// The bar along the bottom of the screen (keys and buttons).
void draw_footer(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* hints, float unit);
// One row of a page, once drawn: the amber bar, its lines and dots, and when selected the feather. `dl` is the window's
// list (the bar goes over the row), `fg` the foreground list (the feather sits in the margin, outside the clip).
void draw_row(ImDrawList* dl, ImDrawList* fg, float x0, float top, float x1, float bottom, bool hot, float unit);

}  // namespace torecomp::overlay::theme
