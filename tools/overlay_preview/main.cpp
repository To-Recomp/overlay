// SPDX-License-Identifier: MIT
// Opens a window with a flat picture and the real overlay over it, for any manifest, without a game: for looking at the
// overlay and trying the settings (they are written to the configuration files exactly as in a game). Not run by ctest.
//
//   overlay_preview --manifest FILE [--data DIR] [--open] [--frames N] [--size WxH]
//
//   --manifest FILE  the game's recomplauncher.json (required)
//   --data DIR       the instance data folder, {data} in the manifest's paths (default ./preview-data, created)
//   --open           start with the overlay open (otherwise F1 or the gamepad's Guide button opens it)
//   --frames N       close the window after N frames (default: until it is closed or Quit is chosen)
//   --size WxH       window size in pixels (default 1280x720)
//
// The window is made here with SDL3 only; the preview's Host lists the audio devices and gamepads SDL sees and does the
// key capture from SDL events, which is what a runtime's Host has to do too.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "torecomp/overlay/overlay.h"

namespace ov = torecomp::overlay;

namespace {

// The names the launcher accepts for the keys SDL spells differently.
std::string launcher_key_name(SDL_Scancode scancode) {
    const std::string n = SDL_GetScancodeName(scancode);
    if (n == "Left Shift" || n == "Right Shift") return "Shift";
    if (n == "Left Ctrl" || n == "Right Ctrl") return "Ctrl";
    if (n == "Left Alt" || n == "Right Alt") return "Alt";
    if (n == "PageUp") return "Page Up";
    if (n == "PageDown") return "Page Down";
    if (n == "CapsLock") return "Caps Lock";
    return n;
}

const char* pad_button_name(Uint8 button) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH: return "A";
        case SDL_GAMEPAD_BUTTON_EAST: return "B";
        case SDL_GAMEPAD_BUTTON_WEST: return "X";
        case SDL_GAMEPAD_BUTTON_NORTH: return "Y";
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "LB";
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB";
        case SDL_GAMEPAD_BUTTON_START: return "Start";
        case SDL_GAMEPAD_BUTTON_BACK: return "Back";
        case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "L3";
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad Up";
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad Down";
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad Left";
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad Right";
        default: return nullptr;
    }
}

// A stick pushed past two thirds of its travel, or a trigger pulled that far.
const char* pad_axis_name(Uint8 axis, Sint16 value) {
    constexpr Sint16 kThreshold = 21000;
    const bool positive = value > 0;
    if (value > -kThreshold && value < kThreshold) return nullptr;
    switch (axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: return positive ? "Left Stick Right" : "Left Stick Left";
        case SDL_GAMEPAD_AXIS_LEFTY: return positive ? "Left Stick Down" : "Left Stick Up";
        case SDL_GAMEPAD_AXIS_RIGHTX: return positive ? "Right Stick Right" : "Right Stick Left";
        case SDL_GAMEPAD_AXIS_RIGHTY: return positive ? "Right Stick Down" : "Right Stick Up";
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return positive ? "LT" : nullptr;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return positive ? "RT" : nullptr;
        default: return nullptr;
    }
}

class PreviewHost : public ov::Host {
public:
    std::vector<std::string> list(const std::string& name) override {
        std::vector<std::string> out;
        int count = 0;
        if (name == "audio.devices") {
            if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count)) {
                for (int i = 0; i < count; ++i)
                    if (const char* n = SDL_GetAudioDeviceName(ids[i])) out.push_back(n);
                SDL_free(ids);
            }
        } else if (name == "gamepads") {
            if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
                for (int i = 0; i < count; ++i)
                    if (const char* n = SDL_GetGamepadNameForID(ids[i])) out.push_back(n);
                SDL_free(ids);
            }
        }
        return out;
    }

    void changed(const ov::Setting& setting) override { std::printf("changed: %s\n", setting.id.c_str()); }

    void begin_capture(bool pad) override {
        capture_ = true;
        capture_pad_ = pad;
        captured_.clear();
    }
    bool capturing() override { return capture_; }
    bool poll_capture(std::string& name) override {
        if (captured_.empty()) return false;
        name = captured_;
        captured_.clear();
        capture_ = false;
        return true;
    }
    void cancel_capture() override {
        capture_ = false;
        captured_.clear();
    }

    bool take_toggle_request() override {
        const bool r = toggle_;
        toggle_ = false;
        return r;
    }
    void quit() override { quit_ = true; }
    bool quit_requested() const { return quit_; }

    // Every event, before the overlay sees it: the Guide button toggles the overlay open or closed.
    void watch(const SDL_Event& e) {
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) toggle_ = true;
    }
    // The events the overlay did not take: a runtime's own loop sees them next, the capture among its readers.
    void on_event(const SDL_Event& e) {
        if (!capture_ || !captured_.empty()) return;
        if (!capture_pad_) {
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) captured_ = launcher_key_name(e.key.scancode);
        } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (const char* n = pad_button_name(e.gbutton.button)) captured_ = n;
        } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
            if (const char* n = pad_axis_name(e.gaxis.axis, e.gaxis.value)) captured_ = n;
        }
    }

private:
    bool capture_ = false, capture_pad_ = false, toggle_ = false, quit_ = false;
    std::string captured_;
};

void usage(const char* program) {
    std::fprintf(stderr, "usage: %s --manifest FILE [--data DIR] [--open] [--frames N] [--size WxH]\n", program);
}

}  // namespace

int main(int argc, char** argv) {
    std::string manifest, data = "./preview-data";
    bool open = false;
    long frames = -1;
    int width = 1280, height = 720;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--manifest") && i + 1 < argc) manifest = argv[++i];
        else if (!std::strcmp(argv[i], "--data") && i + 1 < argc) data = argv[++i];
        else if (!std::strcmp(argv[i], "--open")) open = true;
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--size") && i + 1 < argc && std::sscanf(argv[i + 1], "%dx%d", &width, &height) == 2) ++i;
        else {
            usage(argv[0]);
            return 2;
        }
    }
    if (manifest.empty()) {
        usage(argv[0]);
        return 2;
    }
    std::error_code ec;
    std::filesystem::create_directories(data, ec);

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        // No audio device is not a reason to give up: the list is just empty.
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
            std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
            return 1;
        }
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window* window = SDL_CreateWindow("overlay preview", width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : nullptr;
    if (!context) {
        std::fprintf(stderr, "cannot create a window with an OpenGL 3.3 context: %s\n", SDL_GetError());
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_MakeCurrent(window, context);
    SDL_GL_SetSwapInterval(1);

    // The only two GL calls the preview makes itself: a flat picture for the overlay to sit on.
    using ClearColorFn = void (*)(float, float, float, float);
    using ClearFn = void (*)(unsigned int);
    const auto gl_clear_color = reinterpret_cast<ClearColorFn>(SDL_GL_GetProcAddress("glClearColor"));
    const auto gl_clear = reinterpret_cast<ClearFn>(SDL_GL_GetProcAddress("glClear"));

    // The gamepads must be open to send events (the overlay's backend opens its own handles too).
    {
        int count = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
            for (int i = 0; i < count; ++i) SDL_OpenGamepad(ids[i]);
            SDL_free(ids);
        }
    }

    PreviewHost host;
    ov::Options options;
    options.manifest_path = manifest;
    options.paths.data = data;
    options.paths.install = std::filesystem::path(manifest).parent_path().string();
    const char* home = std::getenv("HOME");
    options.paths.home = home ? home : data;
    options.paths.documents = options.paths.local = options.paths.config = data;
    options.host = &host;
    std::string error;
    std::unique_ptr<ov::Overlay> overlay = ov::Overlay::create(window, options, error);
    if (!overlay) {
        std::fprintf(stderr, "overlay: %s\n", error.c_str());
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    if (open) overlay->set_visible(true);

    bool running = true;
    double fps = 0.0;
    Uint64 last = SDL_GetPerformanceCounter();
    for (long n = 0; running && (frames < 0 || n < frames); ++n) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) running = false;
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
            host.watch(e);
            if (overlay->process_event(e)) continue;
            host.on_event(e);
        }
        if (overlay->quit_requested() || host.quit_requested()) running = false;

        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        if (gl_clear_color && gl_clear) {
            gl_clear_color(0.0f, 0.19f, 0.31f, 1.0f);  // a dark blue-green, the same every frame
            gl_clear(0x00004000u);                     // GL_COLOR_BUFFER_BIT
        }
        const Uint64 now = SDL_GetPerformanceCounter();
        const double dt = double(now - last) / double(SDL_GetPerformanceFrequency());
        last = now;
        if (dt > 0.0) fps = fps == 0.0 ? 1.0 / dt : fps * 0.9 + 0.1 / dt;
        overlay->draw(w, h, fps);
        SDL_GL_SwapWindow(window);
    }

    overlay.reset();  // before the context it draws with
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
