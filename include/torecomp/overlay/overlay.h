// SPDX-License-Identifier: MIT
//
// The in-game settings overlay: Dear ImGui over the program's window, in the style of the option screen of Tales of
// Vesperia, the same for every game of the series on every platform. Its pages and rows come from the game's manifest
// (include/torecomp/overlay/model.h); it adds a Help page and a Quit page of its own. Opened and closed with F1 or the
// pad's Guide button (Host::take_toggle_request); navigated like a console menu: Up / Down between rows, Left / Right
// change the value, A / Enter act, B / Esc close, LB / RB or Page Up / Down switch pages.
//
// Called from the thread that owns the window's OpenGL context (the one that presents frames).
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

// The overlay's six RGBA colours; the default is the Vesperia brown and amber. A game may recolour it.
struct Palette {
    float panel_top[4], panel_bottom[4], frame[4], highlight[4], text[4], text_dim[4];
};
Palette default_palette();

class Overlay {
public:
    // Reads the manifest, opens the configuration files, starts ImGui and its SDL3 / OpenGL 3 backends on the window's
    // current context. Null with `error` when the manifest cannot be read or the backends cannot start.
    static std::unique_ptr<Overlay> create(SDL_Window* window, const Options& options, std::string& error);
    ~Overlay();

    // True when the overlay consumed the event (it is open, or the event is its F1 toggle).
    bool process_event(const SDL_Event& event);
    // Draws the overlay when open and the frame-rate counter when the manifest's `video/stats` is "fps", after the
    // picture and before the buffers are swapped. `game_fps` is the measured rate of presented game frames.
    void draw(int window_w, int window_h, double game_fps);

    bool visible() const;
    void set_visible(bool visible);
    bool quit_requested() const;
    void set_palette(const Palette& palette);

    // The configuration the overlay edits: the program reads its own settings from it too.
    Instance& instance();

private:
    Overlay();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace torecomp::overlay
