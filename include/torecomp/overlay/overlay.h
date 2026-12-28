// SPDX-License-Identifier: MIT
//
// The in-game settings overlay: Dear ImGui over the program's window, the same for every game of the series on every
// platform (the Penpot design "overlay": a navigation on the left, one page of cards on the right). Its pages and rows
// come from the game's manifest (include/torecomp/overlay/model.h) and from what the runtime fills through the Host;
// it adds the Help page, Restart and Quit of its own. Opened and closed with F1 or the pad's Guide button
// (Host::take_toggle_request); navigated like a console menu: Up / Down between rows, Left / Right change the value,
// A / Enter act, B / Esc close, LB / RB or Page Up / Down switch pages.
//
// Two renderers, chosen at build time (TOREC_OVERLAY_OPENGL, TOREC_OVERLAY_VULKAN): OpenGL 3 (create(window, options) and
// draw(w, h)) and Vulkan (include/torecomp/overlay/vulkan.h). All calls come from the thread that presents frames: the
// one that owns the OpenGL context, or the one that submits to the Vulkan queue.
#pragma once

#include <memory>
#include <string>

#include "torecomp/overlay/host.h"
#include "torecomp/overlay/instance.h"

union SDL_Event;
struct SDL_Window;

namespace torecomp::overlay {

struct Options {
    std::string manifest_path;  // the game's recomplauncher.json
    Paths paths;                // where {data}, {install}... are
    Host* host = nullptr;       // not owned; may be null (no devices, no live apply)
};

struct VulkanDevice;
struct VulkanFrame;
namespace detail {
class Backend;
}

// The overlay's colours (RGBA, 0 to 1): the design tokens of the same names (docs/UI.md). A game may recolour it; the
// shapes, sizes and fonts are fixed.
struct Palette {
    float bg[4];               // the page behind the content (color.bg)
    float surface[4];          // the sidebar, the cards (color.surface)
    float surface_raised[4];   // buttons, dropdowns, switches that are off (color.surface-raised)
    float border[4];           // fine lines (color.border)
    float text[4];             // color.text
    float text_muted[4];       // secondary text (color.text-muted)
    float accent[4];           // focus, selection, switches that are on, sliders (color.accent)
    float accent_selected[4];  // the background of the current page (color.accent-selected)
    float danger[4];           // Quit, errors (color.danger)
    float danger_bg[4];        // the background of an error (color.danger-bg)
    float warning[4];          // color.warning
    float on_accent[4];        // text on an accent background (color.on-accent)
};
Palette default_palette();

class Overlay {
public:
    // Reads the manifest, opens the configuration files, starts ImGui and its SDL3 / OpenGL 3 backends on the window's
    // current context. Null with `error` when the manifest cannot be read or the backends cannot start.
    static std::unique_ptr<Overlay> create(SDL_Window* window, const Options& options, std::string& error);
    // The same over Vulkan (vulkan.h): the window has SDL_WINDOW_VULKAN and `device` renders to its swapchain.
    static std::unique_ptr<Overlay> create(SDL_Window* window, const VulkanDevice& device, const Options& options, std::string& error);
    ~Overlay();

    // True when the overlay consumed the event (it is open, or the event is its F1 toggle).
    bool process_event(const SDL_Event& event);
    // Draws the overlay when open and the statistics when the manifest's `video/stats` is "fps" or "detailed", after
    // the picture and before the buffers are swapped. `game_fps` is the measured rate of presented game frames.
    void draw(int window_w, int window_h, double game_fps) { draw_frame(window_w, window_h, game_fps, nullptr); }
    // Vulkan: records into `frame.cmd`, opening and closing its own rendering on `frame.view` only when it has
    // something to show.
    void draw(const VulkanFrame& frame, double game_fps);

    bool visible() const;
    // Tells the player something (the outcome of a save state done by its hotkey, a refusal...): in the menu's notice
    // line (error colour when `error`) while the menu is open, else as a toast over the game for about 2.5 seconds, drawn
    // by draw(). Same thread as draw().
    void notify(const std::string& message, bool error = false);
    // True while the menu is open and [emulation] pause_in_menu is on (absent = on): what Host::set_paused was last told.
    // A host that polls instead of waiting for the callback reads this once a frame.
    bool paused() const;
    void set_visible(bool visible);
    bool quit_requested() const;
    void set_palette(const Palette& palette);

    // The configuration the overlay edits: the program reads its own settings from it too.
    Instance& instance();

private:
    Overlay();
    static std::unique_ptr<Overlay> create_with(SDL_Window* window, const Options& options, std::unique_ptr<detail::Backend> backend, std::string& error);
    void draw_frame(int window_w, int window_h, double game_fps, const void* frame);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace torecomp::overlay
