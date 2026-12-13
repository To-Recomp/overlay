// SPDX-License-Identifier: MIT
#include "theme.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// Generated at configure time from assets/SourceSans3-*.ttf (CMakeLists.txt): kFontRegular(Size), kFontSemibold(Size).
#include "font_data.inc"

namespace torecomp::overlay {

namespace {
constexpr float rgb(int v) { return static_cast<float>(v) / 255.0f; }
}  // namespace

// The design's core tokens (Fondations page).
Palette default_palette() {
    return {
        {rgb(0x14), rgb(0x17), rgb(0x1F), 1.0f},  // bg
        {rgb(0x1E), rgb(0x23), rgb(0x2E), 1.0f},  // surface
        {rgb(0x27), rgb(0x2E), rgb(0x3D), 1.0f},  // surface-raised
        {rgb(0x2E), rgb(0x35), rgb(0x45), 1.0f},  // border
        {rgb(0xE8), rgb(0xEC), rgb(0xF4), 1.0f},  // text
        {rgb(0x8A), rgb(0x93), rgb(0xA6), 1.0f},  // text-muted
        {rgb(0x4F), rgb(0x8C), rgb(0xFF), 1.0f},  // accent
        {rgb(0x24), rgb(0x3A), rgb(0x66), 1.0f},  // accent-selected
        {rgb(0xE5), rgb(0x48), rgb(0x4D), 1.0f},  // danger
        {rgb(0x3F), rgb(0x1D), rgb(0x21), 1.0f},  // danger-bg
        {rgb(0xF5), rgb(0xA5), rgb(0x24), 1.0f},  // warning
        {1.0f, 1.0f, 1.0f, 1.0f},                 // on-accent
    };
}

}  // namespace torecomp::overlay

namespace torecomp::overlay::theme {
namespace {

Palette g_palette = default_palette();
ImFont* g_regular = nullptr;
ImFont* g_semibold = nullptr;

constexpr float kPi = 3.14159265f;

ImU32 pack(ImVec4 v) { return ImGui::ColorConvertFloat4ToU32(v); }

}  // namespace

const Palette& palette() { return g_palette; }
void set_palette(const Palette& p) { g_palette = p; }

ImVec4 vec4(const float (&c)[4], float alpha) { return ImVec4(c[0], c[1], c[2], c[3] * alpha); }
ImU32 u32(const float (&c)[4], float alpha) { return pack(vec4(c, alpha)); }

ImU32 mix(ImU32 a, ImU32 b, float t) {
    const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return pack(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}

void load_fonts(ImGuiIO& io) {
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;  // the bytes live in the program
    g_regular = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontRegular), int(kFontRegularSize), 0.0f, &cfg);
    g_semibold = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontSemibold), int(kFontSemiboldSize), 0.0f, &cfg);
    if (!g_regular) g_regular = io.Fonts->AddFontDefault();
    if (!g_semibold) g_semibold = g_regular;
}

ImFont* regular() { return g_regular; }
ImFont* semibold() { return g_semibold; }

// ---------------------------------------------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------------------------------------------
float text_width(ImFont* font, float size, const char* s) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, s).x; }

void text(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* s) { dl->AddText(font, size, at, color, s); }

float wrapped_height(ImFont* font, float size, const char* s, float wrap) { return font->CalcTextSizeA(size, FLT_MAX, wrap, s).y; }

float text_wrapped(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* s, float wrap) {
    dl->AddText(font, size, at, color, s, nullptr, wrap);
    return wrapped_height(font, size, s, wrap);
}

void overline(ImDrawList* dl, ImFont* font, float size, ImVec2 at, ImU32 color, const char* s, float spacing) {
    const std::string src = s;
    float x = at.x;
    for (size_t i = 0; i < src.size();) {
        const unsigned char lead = static_cast<unsigned char>(src[i]);
        const size_t len = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;  // keep a UTF-8 sequence whole
        std::string one = src.substr(i, len);
        if (len == 1 && lead >= 'a' && lead <= 'z') one[0] = static_cast<char>(lead - 'a' + 'A');
        // Latin-1 lower-case letters (U+00E0..U+00FE, not the division sign) are the upper-case ones 0x20 lower.
        if (len == 2 && lead == 0xC3 && static_cast<unsigned char>(one[1]) >= 0xA0 && static_cast<unsigned char>(one[1]) <= 0xBE &&
            static_cast<unsigned char>(one[1]) != 0xB7)
            one[1] = static_cast<char>(static_cast<unsigned char>(one[1]) - 0x20);
        dl->AddText(font, size, ImVec2(x, at.y), color, one.c_str());
        x += text_width(font, size, one.c_str()) + spacing + (lead == ' ' ? spacing : 0.0f);
        i += len;
    }
}

std::string fit(ImFont* font, float size, const char* s, float width) {
    std::string out = s;
    if (text_width(font, size, s) <= width) return out;
    while (!out.empty()) {
        out.pop_back();
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();  // not in the middle of a letter
        if (text_width(font, size, (out + "...").c_str()) <= width) return out + "...";
    }
    return "...";
}

// ---------------------------------------------------------------------------------------------------------------
// Icons: line drawings on a 24 x 24 grid, 1.7 units thick.
// ---------------------------------------------------------------------------------------------------------------
namespace {

struct Pen {
    ImDrawList* dl;
    ImVec2 c;
    float k;  // pixels per grid unit
    ImU32 color;
    ImVec2 p(float x, float y) const { return ImVec2(c.x + (x - 12.0f) * k, c.y + (y - 12.0f) * k); }
    float w() const { return std::max(1.0f, 1.7f * k); }
    void line(float x0, float y0, float x1, float y1) const { dl->AddLine(p(x0, y0), p(x1, y1), color, w()); }
    void rect(float x0, float y0, float x1, float y1, float r = 0.0f) const { dl->AddRect(p(x0, y0), p(x1, y1), color, r * k, 0, w()); }
    void circle(float x, float y, float r) const { dl->AddCircle(p(x, y), r * k, color, 0, w()); }
    void dot(float x, float y, float r) const { dl->AddCircleFilled(p(x, y), r * k, color); }
    void poly(std::initializer_list<ImVec2> pts, bool closed) const {
        std::vector<ImVec2> v;
        for (const ImVec2& q : pts) v.push_back(p(q.x, q.y));
        dl->AddPolyline(v.data(), static_cast<int>(v.size()), color, closed ? ImDrawFlags_Closed : ImDrawFlags_None, w());
    }
    // An arc of the circle (x, y, r) from angle a0 to a1 (degrees, 0 = right, clockwise on screen).
    void arc(float x, float y, float r, float a0, float a1) const {
        dl->PathArcTo(p(x, y), r * k, a0 * kPi / 180.0f, a1 * kPi / 180.0f, 24);
        dl->PathStroke(color, ImDrawFlags_None, w());
    }
};

}  // namespace

void icon(ImDrawList* dl, Icon which, ImVec2 center, float size, ImU32 color) {
    const Pen g{dl, center, size / 24.0f, color};
    switch (which) {
        case Icon::Monitor:
            g.rect(3, 4, 21, 16, 2);
            g.line(12, 16, 12, 20);
            g.line(8, 20, 16, 20);
            break;
        case Icon::FastForward:
            g.poly({{4, 6}, {12, 12}, {4, 18}}, true);
            g.poly({{12, 6}, {20, 12}, {12, 18}}, true);
            break;
        case Icon::Camera:
            g.rect(3, 7, 21, 19, 2);
            g.poly({{8, 7}, {9.5f, 4.5f}, {14.5f, 4.5f}, {16, 7}}, false);
            g.circle(12, 13, 3.4f);
            break;
        case Icon::Speaker:
            g.poly({{4, 9.5f}, {8, 9.5f}, {13, 5.5f}, {13, 18.5f}, {8, 14.5f}, {4, 14.5f}}, true);
            g.arc(13, 12, 4.5f, -45, 45);
            g.arc(13, 12, 8.0f, -45, 45);
            break;
        case Icon::Gamepad:
            g.poly({{7, 7.5f}, {17, 7.5f}, {21.2f, 9.5f}, {22, 15}, {20, 17.5f}, {17.5f, 16}, {15.5f, 14}, {8.5f, 14}, {6.5f, 16},
                    {4, 17.5f}, {2, 15}, {2.8f, 9.5f}},
                   true);
            g.line(7.5f, 9.5f, 7.5f, 12.5f);
            g.line(6, 11, 9, 11);
            g.dot(15.5f, 10.2f, 0.9f);
            g.dot(17.8f, 11.8f, 0.9f);
            break;
        case Icon::Globe: {
            g.circle(12, 12, 9);
            g.line(3, 12, 21, 12);
            std::vector<ImVec2> pts;
            for (int i = 0; i < 32; ++i) {
                const float a = 2.0f * kPi * float(i) / 32.0f;
                pts.push_back(g.p(12 + 4.2f * std::cos(a), 12 + 9.0f * std::sin(a)));
            }
            dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), color, ImDrawFlags_Closed, g.w());
            break;
        }
        case Icon::Card:
            g.poly({{6, 3}, {15, 3}, {19, 7}, {19, 21}, {6, 21}}, true);
            g.line(9, 3, 9, 7);
            g.line(12, 3, 12, 7);
            g.line(15, 3, 15, 7);
            break;
        case Icon::Save:
            g.poly({{4, 4}, {17, 4}, {20, 7}, {20, 20}, {4, 20}}, true);
            g.rect(8, 4, 15, 9);
            g.rect(7, 13, 17, 20);
            break;
        case Icon::Cube:
            g.poly({{12, 3}, {20, 7.5f}, {20, 16.5f}, {12, 21}, {4, 16.5f}, {4, 7.5f}}, true);
            g.poly({{4, 7.5f}, {12, 12}, {20, 7.5f}}, false);
            g.line(12, 12, 12, 21);
            break;
        case Icon::Wand:
            g.line(4, 20, 14, 10);
            g.line(5, 19, 6.4f, 20.4f);
            g.line(12, 3.5f, 12, 7);
            g.line(10.2f, 5.2f, 13.8f, 5.2f);
            g.line(19, 12, 19, 16);
            g.line(17, 14, 21, 14);
            g.line(17.5f, 4, 17.5f, 6.5f);
            g.line(16.25f, 5.25f, 18.75f, 5.25f);
            break;
        case Icon::Help:
            g.circle(12, 12, 9);
            g.arc(12, 10, 3.0f, 180, 400);
            g.line(12, 13, 12, 14.6f);
            g.dot(12, 17.2f, 0.9f);
            break;
        case Icon::Restart:
            g.arc(12, 12, 8.0f, 150, 405);
            g.poly({{3.5f, 4.5f}, {4.8f, 9.3f}, {9.6f, 8.2f}}, false);
            break;
        case Icon::Exit:
            g.poly({{10, 4}, {4, 4}, {4, 20}, {10, 20}}, false);
            g.line(9, 12, 20, 12);
            g.poly({{16, 8}, {20, 12}, {16, 16}}, false);
            break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Components
// ---------------------------------------------------------------------------------------------------------------
void shadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float u) {
    // A soft shadow, lower than the box: rings of growing size and falling opacity.
    for (int i = 14; i >= 1; --i) {
        const float grow = float(i) * 2.2f * u, a = 0.020f * float(15 - i) / 14.0f;
        dl->AddRectFilled(ImVec2(min.x - grow, min.y - grow + 14.0f * u), ImVec2(max.x + grow, max.y + grow + 14.0f * u), IM_COL32(0, 0, 0, int(a * 255.0f * 1.6f)),
                          radius + grow);
    }
}

void panel(ImDrawList* dl, ImVec2 min, ImVec2 max, float u) {
    const float r = tok::radius_lg * u, side = tok::sidebar_w * u;
    shadow(dl, min, max, r, u);
    dl->AddRectFilled(min, max, u32(g_palette.bg), r);
    dl->AddRectFilled(min, ImVec2(min.x + side, max.y), u32(g_palette.surface), r, ImDrawFlags_RoundCornersLeft);
    dl->AddRect(min, max, u32(g_palette.border), r, 0, std::max(1.0f, u));
}

void card(ImDrawList* dl, ImVec2 min, ImVec2 max, float u) {
    dl->AddRectFilled(min, max, u32(g_palette.surface, 0.5f), tok::radius_md * u);
    dl->AddRect(min, max, u32(g_palette.border), tok::radius_md * u, 0, std::max(1.0f, u));
}

void divider(ImDrawList* dl, float x0, float x1, float y, float u) { dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), u32(g_palette.border), std::max(1.0f, u)); }

void focus_ring(ImDrawList* dl, ImVec2 min, ImVec2 max, float radius, float u) {
    dl->AddRect(ImVec2(min.x - u, min.y - u), ImVec2(max.x + u, max.y + u), u32(g_palette.accent), radius + u, 0, std::max(2.0f, 2.0f * u));
}

float button_width(const char* label, float u) { return text_width(semibold(), tok::font_control * u, label) + 2.0f * tok::space_xl * u; }

void button(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* label, ButtonStyle style, bool hot, bool focus, bool enabled, float u) {
    const float alpha = enabled ? 1.0f : 0.4f;
    ImU32 bg = u32(g_palette.surface_raised), fg = u32(g_palette.text);
    if (style == ButtonStyle::Primary) bg = u32(g_palette.accent), fg = u32(g_palette.on_accent);
    if (style == ButtonStyle::Danger) bg = u32(g_palette.danger), fg = u32(g_palette.on_accent);
    if (hot && enabled) bg = mix(bg, IM_COL32(255, 255, 255, 255), 0.08f);
    const float r = tok::radius_sm * u;
    dl->AddRectFilled(min, max, mix(bg & 0x00FFFFFF, bg, alpha), r);
    if (style == ButtonStyle::Secondary) dl->AddRect(min, max, u32(g_palette.border, alpha), r, 0, std::max(1.0f, u));
    const float size = tok::font_control * u;
    const float w = text_width(semibold(), size, label);
    const ImU32 fgc = (fg & 0x00FFFFFF) | (static_cast<ImU32>(float((fg >> 24) & 0xFF) * alpha) << 24);
    text(dl, semibold(), size, ImVec2(min.x + (max.x - min.x - w) * 0.5f, min.y + (max.y - min.y - size) * 0.5f - u * 0.5f), fgc, label);
    if (focus) focus_ring(dl, min, max, r, u);
}

void toggle(ImDrawList* dl, ImVec2 min, bool on, bool hot, bool focus, bool enabled, float u) {
    const float w = tok::toggle_w * u, h = tok::toggle_h * u, alpha = enabled ? 1.0f : 0.4f;
    const ImVec2 max(min.x + w, min.y + h);
    ImU32 bg = on ? u32(g_palette.accent, alpha) : u32(g_palette.surface_raised, alpha);
    if (hot && enabled) bg = mix(bg, IM_COL32(255, 255, 255, 255), 0.08f);
    dl->AddRectFilled(min, max, bg, h * 0.5f);
    if (!on) dl->AddRect(min, max, u32(g_palette.border, alpha), h * 0.5f, 0, std::max(1.0f, u));
    const float r = h * 0.5f - 4.0f * u;
    const float cx = on ? max.x - h * 0.5f : min.x + h * 0.5f;
    dl->AddCircleFilled(ImVec2(cx, min.y + h * 0.5f), r, on ? u32(g_palette.on_accent, alpha) : u32(g_palette.text_muted, alpha));
    if (focus) focus_ring(dl, min, max, h * 0.5f, u);
}

void dropdown(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* value, bool open, bool hot, bool focus, bool enabled, float u) {
    const float alpha = enabled ? 1.0f : 0.4f, r = tok::radius_sm * u;
    ImU32 bg = u32(g_palette.surface_raised, alpha);
    if ((hot || open) && enabled) bg = mix(bg, IM_COL32(255, 255, 255, 255), 0.06f);
    dl->AddRectFilled(min, max, bg, r);
    dl->AddRect(min, max, u32(g_palette.border, alpha), r, 0, std::max(1.0f, u));
    const float size = tok::font_control * u, pad = tok::space_lg * u;
    const float room = max.x - min.x - 2.0f * pad - 12.0f * u - 8.0f * u;
    const std::string shown = fit(regular(), size, value, room);
    text(dl, regular(), size, ImVec2(min.x + pad, min.y + (max.y - min.y - size) * 0.5f - u * 0.5f), u32(g_palette.text, alpha), shown.c_str());
    const ImVec2 c(max.x - pad - 4.0f * u, (min.y + max.y) * 0.5f);
    const float t = 4.0f * u;
    dl->AddTriangleFilled(ImVec2(c.x - t, c.y - t * 0.5f), ImVec2(c.x + t, c.y - t * 0.5f), ImVec2(c.x, c.y + t * 0.6f), u32(g_palette.text_muted, alpha));
    if (focus) focus_ring(dl, min, max, r, u);
}

void dropdown_menu(ImDrawList* dl, ImVec2 min, ImVec2 max, float u) {
    shadow(dl, min, max, tok::radius_md * u, u);
    dl->AddRectFilled(min, max, u32(g_palette.surface_raised), tok::radius_md * u);
    dl->AddRect(min, max, u32(g_palette.border), tok::radius_md * u, 0, std::max(1.0f, u));
}

void dropdown_option(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* label, bool current, bool hot, float u) {
    if (hot) dl->AddRectFilled(min, max, u32(g_palette.accent_selected), tok::radius_sm * u);
    const float size = tok::font_control * u;
    const std::string shown = fit(regular(), size, label, max.x - min.x - 2.0f * tok::space_lg * u - 20.0f * u);
    text(dl, current ? semibold() : regular(), size, ImVec2(min.x + tok::space_lg * u, min.y + (max.y - min.y - size) * 0.5f - u * 0.5f),
         u32(current ? g_palette.accent : g_palette.text), shown.c_str());
}

void slider(ImDrawList* dl, ImVec2 track_min, float value01, bool hot, bool focus, bool enabled, float u) {
    const float alpha = enabled ? 1.0f : 0.4f, w = tok::slider_track * u, th = 6.0f * u, cy = track_min.y;
    const float v = std::clamp(value01, 0.0f, 1.0f), x = track_min.x + w * v;
    dl->AddRectFilled(ImVec2(track_min.x, cy - th * 0.5f), ImVec2(track_min.x + w, cy + th * 0.5f), u32(g_palette.surface_raised, alpha), th * 0.5f);
    dl->AddRectFilled(ImVec2(track_min.x, cy - th * 0.5f), ImVec2(x, cy + th * 0.5f), u32(g_palette.accent, alpha), th * 0.5f);
    const float r = (hot ? 9.0f : 8.0f) * u;
    dl->AddCircleFilled(ImVec2(x, cy), r, u32(g_palette.text, alpha));
    if (focus) dl->AddCircle(ImVec2(x, cy), r + 3.0f * u, u32(g_palette.accent), 0, std::max(2.0f, 2.0f * u));
}

void nav_item(ImDrawList* dl, ImVec2 min, ImVec2 max, Icon which, const char* label, bool active, bool hot, bool focus, bool danger, float u) {
    const float r = tok::radius_md * u;
    if (active) {
        dl->AddRectFilled(min, max, u32(g_palette.accent_selected), r);
        dl->AddRect(min, max, u32(g_palette.accent), r, 0, std::max(1.0f, u));
    } else if (hot) {
        dl->AddRectFilled(min, max, u32(g_palette.surface_raised, 0.6f), r);
    }
    const ImU32 fg = danger ? u32(g_palette.danger) : u32(active ? g_palette.text : g_palette.text_muted);
    const float cy = (min.y + max.y) * 0.5f;
    icon(dl, which, ImVec2(min.x + tok::space_lg * u + 10.0f * u, cy), 20.0f * u, fg);
    const float size = tok::font_control * u;
    text(dl, regular(), size, ImVec2(min.x + 48.0f * u, cy - size * 0.5f - u * 0.5f), fg, label);
    if (focus) focus_ring(dl, min, max, r, u);
}

void scrollbar(ImDrawList* dl, ImVec2 track_min, ImVec2 track_max, float start01, float size01, float u) {
    const float w = tok::scrollbar_w * u, h = track_max.y - track_min.y;
    dl->AddRectFilled(track_min, ImVec2(track_min.x + w, track_max.y), u32(g_palette.surface), w * 0.5f);
    const float top = track_min.y + h * start01, bottom = top + std::max(h * size01, 24.0f * u);
    dl->AddRectFilled(ImVec2(track_min.x, top), ImVec2(track_min.x + w, std::min(bottom, track_max.y)), u32(g_palette.accent), w * 0.5f);
}

void note(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* message, bool error, float u) {
    const float r = tok::radius_md * u;
    dl->AddRectFilled(min, max, error ? u32(g_palette.danger_bg) : u32(g_palette.surface), r);
    dl->AddRect(min, max, error ? u32(g_palette.danger, 0.6f) : u32(g_palette.border), r, 0, std::max(1.0f, u));
    const float size = tok::font_control * u;
    const std::string shown = fit(regular(), size, message, max.x - min.x - 2.0f * tok::space_lg * u);
    text(dl, regular(), size, ImVec2(min.x + tok::space_lg * u, min.y + (max.y - min.y - size) * 0.5f - u * 0.5f),
         error ? u32(g_palette.text) : u32(g_palette.text_muted), shown.c_str());
}

}  // namespace torecomp::overlay::theme
