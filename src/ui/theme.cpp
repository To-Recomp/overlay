// SPDX-License-Identifier: MIT
#include "theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

// Generated at configure time from assets/Cabin.ttf (CMakeLists.txt): `kFontData`, `kFontSize`.
#include "font_data.inc"

namespace torecomp::overlay {

// The Vesperia brown and amber (declared in overlay.h).
Palette default_palette() {
    return {{0.34f, 0.22f, 0.10f, 0.50f}, {0.24f, 0.15f, 0.07f, 0.55f}, {1.0f, 0.88f, 0.60f, 1.0f},
            {1.0f, 0.88f, 0.48f, 1.0f},   {1.0f, 0.97f, 0.88f, 1.0f},   {0.78f, 0.68f, 0.55f, 1.0f}};
}

}  // namespace torecomp::overlay

namespace torecomp::overlay::theme {
namespace {

Palette g_palette = default_palette();
ImVec2 g_display(1280.0f, 720.0f);

ImVec4 vec(const float (&c)[4]) { return ImVec4(c[0], c[1], c[2], c[3]); }
ImU32 col(ImVec4 c) { return ImGui::ColorConvertFloat4ToU32(c); }
ImU32 C(float r, float g, float b, float a = 1.0f) { return col(ImVec4(r, g, b, a)); }
ImVec4 rgba(float r, float g, float b, float a = 1.0f) { return ImVec4(r, g, b, a); }

// Dark text shadow, offset down and right: what the series puts under every line of menu text.
void shadowed_text(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* text, float unit, ImU32 shadow,
                   float wrap = 0.0f) {
    dl->AddText(font, size, ImVec2(at.x + 1.5f * unit, at.y + 1.5f * unit), shadow, text, nullptr, wrap);
    dl->AddText(font, size, at, color, text, nullptr, wrap);
}

float hash01(int i) {
    const float x = std::sin(float(i) * 12.9898f + 78.233f) * 43758.5453f;
    return x - std::floor(x);
}

// The feather that points at the selected row: a leaf-shaped blade and its quill.
void draw_feather(ImDrawList* dl, ImVec2 c, float r, ImU32 fill, ImU32 edge) {
    const ImVec2 base(c.x - r * 1.1f, c.y + r * 0.9f), tip(c.x + r * 1.3f, c.y - r * 0.9f);
    dl->PathLineTo(base);
    dl->PathBezierCubicCurveTo(ImVec2(c.x - r * 0.9f, c.y - r * 0.7f), ImVec2(c.x + r * 0.2f, c.y - r * 1.2f), tip);
    dl->PathBezierCubicCurveTo(ImVec2(c.x + r * 1.2f, c.y + r * 0.1f), ImVec2(c.x - r * 0.1f, c.y + r * 1.1f), base);
    dl->PathFillConvex(fill);
    dl->AddLine(ImVec2(base.x - r * 0.5f, base.y + r * 0.4f), ImVec2(c.x + r * 0.9f, c.y - r * 0.6f), edge, 1.2f);
}

}  // namespace

const Palette& palette() { return g_palette; }
void set_palette(const Palette& p) { g_palette = p; }

ImVec4 highlight() { return vec(g_palette.highlight); }
ImVec4 error() { return ImVec4(1.0f, 0.45f, 0.40f, 1.0f); }
ImVec4 with_alpha(ImVec4 c, float a) {
    c.w = a;
    return c;
}

void load_font(ImGuiIO& io) {
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;  // the bytes live in the program
    if (!io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontData), int(kFontSize), 0.0f, &cfg)) io.Fonts->AddFontDefault();
}

void begin_frame(ImVec2 display) { g_display = display; }

Layout layout(ImVec2 display, float fs) {
    // The rows float on the screen, under a title that belongs to the screen, not to the window.
    const ImVec2 size(std::min(display.x * 0.76f, fs * 50.0f), std::min(display.y * 0.64f, fs * 30.0f));
    return {ImVec2((display.x - size.x) * 0.5f, display.y * 0.22f), size};
}

void apply(ImGuiStyle& st, float base_font_size) {
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = st.ChildRounding = st.FrameRounding = st.PopupRounding = st.GrabRounding = st.TabRounding = 0.0f;
    st.ScrollbarRounding = 0.0f;
    st.WindowBorderSize = 0.0f;  // there is no window to frame
    st.PopupBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    st.ChildBorderSize = 0.0f;
    st.WindowPadding = ImVec2(8.0f, 10.0f);
    st.FramePadding = ImVec2(12.0f, 6.0f);
    st.ItemSpacing = ImVec2(12.0f, 10.0f);
    st.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    st.ScrollbarSize = 12.0f;
    st.GrabMinSize = 18.0f;
    st.TabBarOverlineSize = 2.0f;
    st.TabBarBorderSize = 1.0f;
    st.FontSizeBase = base_font_size;

    const Palette& p = g_palette;
    const ImVec4 top = vec(p.panel_top), bottom = vec(p.panel_bottom), frame = vec(p.frame), hi = vec(p.highlight);
    const ImVec4 text = vec(p.text), dim = vec(p.text_dim);
    const ImVec4 amber = rgba(0.85f, 0.58f, 0.22f, 1.0f);
    const ImVec4 edge = with_alpha(frame, 0.40f);

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = dim;
    c[ImGuiCol_WindowBg] = rgba(0.10f, 0.06f, 0.04f, 0.88f);  // the small windows (frame-rate counter)
    c[ImGuiCol_ChildBg] = rgba(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = rgba(0.16f, 0.10f, 0.06f, 0.98f);
    c[ImGuiCol_Border] = edge;
    c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0);
    c[ImGuiCol_TitleBg] = bottom;
    c[ImGuiCol_TitleBgActive] = top;
    c[ImGuiCol_FrameBg] = rgba(0.08f, 0.05f, 0.02f, 0.45f);
    c[ImGuiCol_FrameBgHovered] = rgba(1.0f, 0.78f, 0.35f, 0.22f);
    c[ImGuiCol_FrameBgActive] = with_alpha(hi, 0.40f);
    c[ImGuiCol_CheckMark] = hi;
    c[ImGuiCol_SliderGrab] = hi;
    c[ImGuiCol_SliderGrabActive] = rgba(1, 1, 1, 1);
    c[ImGuiCol_Button] = rgba(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ButtonHovered] = rgba(1.0f, 0.78f, 0.35f, 0.35f);
    c[ImGuiCol_ButtonActive] = with_alpha(hi, 0.50f);
    c[ImGuiCol_Header] = with_alpha(amber, 0.35f);
    c[ImGuiCol_HeaderHovered] = with_alpha(amber, 0.55f);
    c[ImGuiCol_HeaderActive] = with_alpha(hi, 0.50f);
    c[ImGuiCol_Separator] = with_alpha(frame, 0.30f);
    c[ImGuiCol_Tab] = rgba(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TabHovered] = with_alpha(amber, 0.35f);
    c[ImGuiCol_TabSelected] = with_alpha(amber, 0.55f);
    c[ImGuiCol_TabSelectedOverline] = with_alpha(frame, 0.90f);
    c[ImGuiCol_TabDimmed] = rgba(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TabDimmedSelected] = with_alpha(amber, 0.35f);
    c[ImGuiCol_TabDimmedSelectedOverline] = with_alpha(frame, 0.60f);
    c[ImGuiCol_ScrollbarBg] = rgba(0, 0, 0, 0.25f);
    c[ImGuiCol_ScrollbarGrab] = with_alpha(frame, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered] = with_alpha(frame, 0.80f);
    c[ImGuiCol_ScrollbarGrabActive] = hi;
    c[ImGuiCol_TableHeaderBg] = rgba(0.20f, 0.12f, 0.06f, 0.75f);
    c[ImGuiCol_TableBorderStrong] = edge;
    c[ImGuiCol_TableBorderLight] = with_alpha(frame, 0.15f);
    c[ImGuiCol_TableRowBg] = rgba(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = rgba(1.0f, 1.0f, 1.0f, 0.04f);
    c[ImGuiCol_NavCursor] = hi;
}

void draw_backdrop(ImDrawList* dl, ImVec2 display) {
    // Brown dusk with drifting golden specks.
    const ImU32 top = C(0.19f, 0.11f, 0.07f, 0.94f), bottom = C(0.09f, 0.05f, 0.04f, 0.96f);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), display, top, top, bottom, bottom);
    const float t = float(ImGui::GetTime());
    for (int i = 0; i < 46; ++i) {
        const float x = hash01(i) * display.x;
        const float y = std::fmod(hash01(i + 100) * display.y + t * (4.0f + 9.0f * hash01(i + 200)), display.y);
        const float r = (1.5f + 4.0f * hash01(i + 300)) * display.y / 720.0f;
        const float a = 0.10f + 0.10f * std::sin(t * 1.3f + float(i));
        dl->AddCircleFilled(ImVec2(x, y), r * 2.6f, C(1.0f, 0.78f, 0.35f, a * 0.35f));
        dl->AddCircleFilled(ImVec2(x, y), r, C(1.0f, 0.88f, 0.55f, a * 1.6f));
    }
}

void draw_panel_frame(ImDrawList* dl, ImVec2 min, ImVec2 max, float unit) {
    // No window: four white dots mark the corners of the block of rows.
    for (const ImVec2 c : {ImVec2(min.x, min.y), ImVec2(max.x, min.y), ImVec2(min.x, max.y), ImVec2(max.x, max.y)})
        dl->AddCircleFilled(c, 2.6f * unit, C(1.0f, 0.96f, 0.85f, 0.9f));
}

float draw_title(ImDrawList* dl, ImVec2 /*min*/, ImVec2 /*max*/, const char* title, float /*unit*/) {
    const Palette& p = g_palette;
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * 1.9f;
    const ImVec2 d = g_display;
    const float u = d.y / 720.0f;
    // A spiral, spaced capitals, and a line that glows and fades out to the right.
    ImVec2 at(d.x * 0.10f, d.y * 0.065f);
    const ImVec2 sc(d.x * 0.065f, at.y + size * 0.55f);
    std::vector<ImVec2> spiral;
    for (int i = 0; i <= 48; ++i) {  // one and a half turns
        const float k = float(i) / 48.0f, a = k * 9.4f, r = (3.0f + 17.0f * (1.0f - k)) * u;
        spiral.push_back(ImVec2(sc.x + std::cos(a + 2.0f) * r, sc.y + std::sin(a + 2.0f) * r));
    }
    dl->AddPolyline(spiral.data(), int(spiral.size()), C(1.0f, 0.85f, 0.45f, 0.95f), 0, 2.4f * u);
    float height = 0.0f;
    for (const char* c = title; *c; ++c) {
        const char one[2] = {char(std::toupper(static_cast<unsigned char>(*c))), 0};
        const ImVec2 cs = font->CalcTextSizeA(size, 1e9f, 0.0f, one);
        shadowed_text(dl, font, size, at, col(vec(p.text)), one, u, C(0.12f, 0.06f, 0.02f, 0.8f));
        at.x += cs.x + 5.0f * u;
        height = std::max(height, cs.y);
    }
    const float ly = d.y * 0.065f + height + 8.0f * u;
    const float x1 = d.x * 0.70f;
    const ImU32 bright = C(1.0f, 0.82f, 0.45f, 0.95f), none = C(1.0f, 0.82f, 0.45f, 0.0f);
    dl->AddRectFilledMultiColor(ImVec2(0, ly - 5.0f * u), ImVec2(x1, ly + 6.0f * u), C(1.0f, 0.7f, 0.3f, 0.10f), none, none, C(1.0f, 0.7f, 0.3f, 0.10f));
    dl->AddRectFilledMultiColor(ImVec2(0, ly - 1.6f * u), ImVec2(x1, ly + 2.0f * u), bright, none, none, bright);
    return ly + 12.0f * u;
}

void draw_footer(ImDrawList* dl, ImVec2 /*min*/, ImVec2 /*max*/, const char* hints, float /*unit*/) {
    const Palette& p = g_palette;
    ImFont* font = ImGui::GetFont();
    // A bar across the whole screen, purple at the left and green at the right.
    const ImVec2 d = g_display;
    const float h = d.y * 0.085f, y = d.y - h;
    dl->AddRectFilledMultiColor(ImVec2(0, y), d, C(0.28f, 0.15f, 0.24f, 0.92f), C(0.13f, 0.20f, 0.12f, 0.92f), C(0.13f, 0.20f, 0.12f, 0.92f),
                                C(0.28f, 0.15f, 0.24f, 0.92f));
    dl->AddLine(ImVec2(0, y), ImVec2(d.x, y), C(1.0f, 0.9f, 0.7f, 0.30f), 1.0f);
    float size = ImGui::GetFontSize() * 1.15f;
    const ImU32 color = col(vec(p.text)), shadow = IM_COL32(0, 0, 20, 190);
    const float unit = d.y / 720.0f, room = d.x * 0.94f;
    ImVec2 ts = font->CalcTextSizeA(size, 1e9f, 0.0f, hints);
    if (ts.x <= room) {  // the hints: one centred line
        shadowed_text(dl, font, size, ImVec2((d.x - ts.x) * 0.5f, y + (h - ts.y) * 0.5f), color, hints, unit, shadow);
        return;
    }
    // A longer text (the help of a setting) is set a little smaller and wrapped inside the bar.
    size = ImGui::GetFontSize();
    ts = font->CalcTextSizeA(size, 1e9f, room, hints);
    shadowed_text(dl, font, size, ImVec2(d.x * 0.03f, y + std::max(0.0f, (h - ts.y) * 0.5f)), color, hints, unit, shadow, room);
}

void draw_row(ImDrawList* dl, ImDrawList* fg, float x0, float top, float x1, float bottom, bool hot, float unit) {
    // Every row is a bar of translucent amber between two fine light lines, with a dot at each end.
    const ImVec4 amber = hot ? rgba(0.88f, 0.60f, 0.22f, 0.50f) : rgba(0.62f, 0.42f, 0.16f, 0.24f);
    dl->AddRectFilled(ImVec2(x0, top), ImVec2(x1, bottom), col(amber));
    const ImU32 line = C(1.0f, 0.93f, 0.72f, hot ? 0.95f : 0.65f);
    dl->AddLine(ImVec2(x0, top), ImVec2(x1, top), line, 1.2f * unit);
    dl->AddLine(ImVec2(x0, bottom), ImVec2(x1, bottom), line, 1.2f * unit);
    for (const ImVec2 c : {ImVec2(x0, top), ImVec2(x1, top), ImVec2(x0, bottom), ImVec2(x1, bottom)})
        dl->AddCircleFilled(c, 2.2f * unit, C(1.0f, 0.97f, 0.88f));
    if (hot) {
        const float cy = (top + bottom) * 0.5f;
        fg->AddCircleFilled(ImVec2(x0 - 20.0f * unit, cy), 17.0f * unit, C(1.0f, 0.8f, 0.3f, 0.13f));
        draw_feather(fg, ImVec2(x0 - 20.0f * unit, cy), 12.0f * unit, C(1.0f, 0.88f, 0.40f), C(0.4f, 0.22f, 0.02f, 0.9f));
    }
}

}  // namespace torecomp::overlay::theme
