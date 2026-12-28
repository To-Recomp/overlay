// SPDX-License-Identifier: MIT
// Opens a window with a flat picture and the real overlay over it, for any manifest, without a game: for looking at the
// overlay and trying the settings (they are written to the configuration files exactly as in a game). Not run by ctest.
//
//   overlay_preview --manifest FILE [--data DIR] [--open] [--demo] [--caps LIST|all] [--frames N] [--size WxH] [--pages K] [--screenshot FILE]
//
//   --manifest FILE  the game's recomplauncher.json (required)
//   --data DIR       the instance data folder, {data} in the manifest's paths (default ./preview-data, created)
//   --open           start with the overlay open (otherwise F1 or the gamepad's Guide button opens it)
//   --caps LIST      the host capabilities to declare, comma separated (speed,pause,states,resolution,widescreen,language) or
//                    "all"; rows whose `requires` names another are hidden (default: none)
//   --demo           fill the pages only a runtime can (capture, memory card, quick saves, mods, cheats, help) with sample rows
//   --toast TEXT     Overlay::notify(TEXT) at the fourth frame (a toast when the overlay is closed)
//   --frames N       close the window after N frames (default: until it is closed or Quit is chosen)
//   --size WxH       window size in pixels (default 1280x720)
//   --pages K        press Page Down K times once the overlay is open (to see a later page)
//   --keys LIST      then press these keys one after the other (SDL names, comma separated: Down,Return,Right,Escape)
//   --screenshot F   write the last frame to F as a binary PPM (P6) before closing
//
// The window is made here with SDL3 only; the preview's Host lists the audio devices and gamepads SDL sees and does the
// key capture from SDL events, which is what a runtime's Host has to do too.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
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

// Sample rows for the pages a runtime fills, so that the preview shows every page of the design. Nothing here does
// anything: the rows only keep the state they are given.
class PreviewHost : public ov::Host {
public:
    bool demo = false;
    std::set<std::string> caps;  // --caps: the capabilities this preview "runtime" declares (Host::supports)

    bool supports(const std::string& capability) override { return caps.count(capability) != 0; }
    void set_paused(bool paused) override { std::printf("paused %d\n", paused ? 1 : 0); }
    // Slots kept in memory: a saved slot holds a counter, a load of an empty slot or of a "foreign" slot 4 is refused.
    ov::StateResult save_state(int slot, const std::string& language) override {
        const bool fr = language == "fr";
        slots_[slot] = "Dec 12 2026, 9:0" + std::to_string(slot) + " PM";
        std::printf("save_state %d\n", slot);
        return {true, fr ? "État sauvegardé dans l'emplacement " + std::to_string(slot) : "State saved to slot " + std::to_string(slot)};
    }
    ov::StateResult load_state(int slot, const std::string& language) override {
        const bool fr = language == "fr";
        std::printf("load_state %d\n", slot);
        if (!slots_.count(slot)) return {false, fr ? "Emplacement vide" : "Slot is empty"};
        if (slot == 4) return {false, fr ? "Cet état vient d'un autre jeu ou d'une autre version." : "This state is from another game or build."};
        return {true, fr ? "État chargé depuis l'emplacement " + std::to_string(slot) : "State loaded from slot " + std::to_string(slot)};
    }
    ov::StateSlot state_info(int slot, const std::string&) override {
        const auto it = slots_.find(slot);
        return it == slots_.end() ? ov::StateSlot{} : ov::StateSlot{true, it->second};
    }

    std::vector<std::string> pages() override {
        if (!demo) return {};
        return {"speed", "capture", "memory-card", "quick-saves", "mods", "cheats", "help"};
    }
    bool can_restart() override { return demo; }
    void restart() override { std::printf("restart\n"); }
    // --demo: sample figures for the detailed statistics (`video/stats` = "detailed" in the main config).
    bool stats(ov::HostStats& out) override {
        if (!demo) return false;
        out.game_fps = 60.0;
        out.render = "2560x2112 > 3440x1440";
        out.rows = {{"GPU", "62% · 4.1 ms", 0.62f},     {"CPU", "34% · PC 21%", 0.34f}, {"Busiest thread", "gp-render 91%", 0.91f},
                    {"RAM", "3.4 GB", -1.0f},           {"VRAM", "6.2 GB / 16.0 GB", 0.39f}, {"Draw calls", "412 / frame", -1.0f},
                    {"Textures kept", "1873", -1.0f},   {"Interpolation", "x2.4 (144 Hz)", -1.0f}};
        return true;
    }

    std::vector<ov::HostSection> sections(const std::string& page) override {
        if (!demo) return {};
        using Kind = ov::HostRow::Kind;
        const auto row = [](Kind kind, std::string id, std::string label, std::string help = {}) {
            ov::HostRow r;
            r.kind = kind;
            r.id = std::move(id);
            r.label = std::move(label);
            r.help = std::move(help);
            return r;
        };
        std::vector<ov::HostSection> out;
        if (page == "speed") {
            ov::HostSection s{"Fast-forward and slow motion", {}, {}};
            ov::HostRow ff = row(Kind::Choice, "ff", "Fast-forward", "Hold Tab, or click the right stick.");
            ff.items = {"x2", "x3", "x4"};
            ff.index = ff_;
            ov::HostRow slow = row(Kind::Choice, "slow", "Slow motion", "Hold `, or click the left stick.");
            slow.items = {"x0.5", "x0.25"};
            slow.index = slow_;
            ov::HostRow audio = row(Kind::Toggle, "audio", "Sound at other speeds");
            audio.on = audio_;
            s.rows = {ff, slow, audio};
            out.push_back(std::move(s));
        } else if (page == "capture") {
            ov::HostSection shots{"Screenshots and video", {}, {}};
            ov::HostRow shot = row(Kind::Buttons, "shot", "Screenshot");
            shot.value = "F12";
            shot.buttons = {"Take"};
            ov::HostRow rec = row(Kind::Buttons, "rec", "Video recording");
            rec.value = "F10";
            rec.buttons = {recording_ ? "Stop" : "Start"};
            shots.rows = {shot, rec};
            out.push_back(std::move(shots));
            ov::HostSection folders{"Folders and ffmpeg", {}, {}};
            ov::HostRow dir = row(Kind::Info, "dir", "Screenshots folder");
            dir.value = "~/Pictures/preview";
            ov::HostRow ffmpeg = row(Kind::Info, "ffmpeg", "ffmpeg");
            ffmpeg.value = "Found in the PATH";
            folders.rows = {dir, ffmpeg};
            out.push_back(std::move(folders));
        } else if (page == "memory-card") {
            ov::HostSection card{"Memory card, port A", {}, {}};
            ov::HostRow info = row(Kind::Info, "card", "Card");
            info.value = "Port A - formatted - 3 saves";
            ov::HostRow import = row(Kind::Buttons, "import", "Import .gci files", "Imported at the next start.");
            import.buttons = {"Choose..."};
            card.rows = {info, import};
            out.push_back(std::move(card));
            ov::HostSection backups{"Card backups", "No file waiting in the import folder.", {}};
            ov::HostRow keep = row(Kind::Choice, "keep", "Copies kept", "0 = off");
            keep.items = {"0", "3", "5", "10"};
            keep.index = keep_;
            ov::HostRow restore = row(Kind::Buttons, "restore", "Dec 12 2026, 8:55 PM");
            restore.buttons = {"Restore"};
            restore.confirm = true;
            backups.rows = {keep, restore};
            out.push_back(std::move(backups));
        } else if (page == "quick-saves") {
            ov::HostSection slots{"Slots (F5 save, F7 load)", {}, {}};
            for (int i = 1; i <= 3; ++i) {
                ov::HostRow r = row(Kind::Buttons, "slot" + std::to_string(i), "Slot " + std::to_string(i), i == 2 ? "Dec 12 2026, 9:04 PM" : "empty");
                r.buttons = i == 2 ? std::vector<std::string>{"Save", "Load"} : std::vector<std::string>{"Save"};
                slots.rows.push_back(r);
            }
            out.push_back(std::move(slots));
            ov::HostSection rewind{"Rewind", {}, {}};
            ov::HostRow keep = row(Kind::Toggle, "rewind", "Keep a rewind buffer", "One state per second.");
            keep.on = rewind_;
            rewind.rows = {keep};
            out.push_back(std::move(rewind));
        } else if (page == "mods") {
            ov::HostSection mods{"Installed mods", "Changes apply at the next start. The first mod has the highest priority.", {}};
            for (const char* name : {"Better UI", "HD Textures", "Debug Tools"}) {
                ov::HostRow r = row(Kind::Toggle, name, name, std::string("v1.0 - ") + (name[0] == 'B' ? "Nova" : "Workshop"));
                r.on = mods_[name];
                mods.rows.push_back(r);
            }
            out.push_back(std::move(mods));
        } else if (page == "cheats") {
            ov::HostSection native{"Native cheats", {}, {}};
            ov::HostRow funds = row(Kind::Buttons, "funds", "Add funds");
            funds.buttons = {"Apply"};
            ov::HostRow god = row(Kind::Toggle, "god", "Invincibility");
            god.on = god_;
            native.rows = {funds, god};
            out.push_back(std::move(native));
            ov::HostSection codes{"Gecko and Action Replay codes", "No code for this game. Import the game's INI file.", {}};
            ov::HostRow ini = row(Kind::Buttons, "ini", "Import an INI");
            ini.buttons = {"Import"};
            codes.rows = {ini};
            out.push_back(std::move(codes));
        } else if (page == "help") {
            ov::HostSection about{"About and play time", {}, {}};
            ov::HostRow time = row(Kind::Info, "time", "Play time");
            time.value = "12 h 40";
            ov::HostRow bug = row(Kind::Buttons, "bug", "Bug report", "Saves the logs and the settings in one file.");
            bug.buttons = {"Create"};
            about.rows = {time, bug};
            out.push_back(std::move(about));
        }
        return out;
    }

    void row_event(const std::string& page, const std::string& row, int value) override {
        std::printf("row: %s/%s = %d\n", page.c_str(), row.c_str(), value);
        if (row == "ff") ff_ = value;
        else if (row == "slow") slow_ = value;
        else if (row == "audio") audio_ = value != 0;
        else if (row == "keep") keep_ = value;
        else if (row == "rewind") rewind_ = value != 0;
        else if (row == "god") god_ = value != 0;
        else if (row == "rec") recording_ = !recording_;
        else if (page == "mods") mods_[row] = value != 0;
    }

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
    std::map<int, std::string> slots_;
    int ff_ = 0, slow_ = 0, keep_ = 2;
    bool audio_ = true, rewind_ = true, god_ = false, recording_ = false;
    std::map<std::string, bool> mods_{{"Better UI", true}, {"HD Textures", false}, {"Debug Tools", false}};
};

void usage(const char* program) {
    std::fprintf(stderr, "usage: %s --manifest FILE [--data DIR] [--open] [--demo] [--caps LIST|all] [--frames N] [--size WxH] [--pages K] [--screenshot FILE]\n", program);
}

// The window's pixels as a binary PPM, through the two GL calls the preview makes itself.
void write_screenshot(const std::string& path, int w, int h) {
    using ReadPixelsFn = void (*)(int, int, int, int, unsigned int, unsigned int, void*);
    const auto read_pixels = reinterpret_cast<ReadPixelsFn>(SDL_GL_GetProcAddress("glReadPixels"));
    if (!read_pixels || w <= 0 || h <= 0) return;
    std::vector<unsigned char> rgba(size_t(w) * size_t(h) * 4);
    read_pixels(0, 0, w, h, 0x1908u /* GL_RGBA */, 0x1401u /* GL_UNSIGNED_BYTE */, rgba.data());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y)  // GL's rows start at the bottom
        for (int x = 0; x < w; ++x) out.write(reinterpret_cast<const char*>(&rgba[(size_t(y) * size_t(w) + size_t(x)) * 4]), 3);
}

}  // namespace

int main(int argc, char** argv) {
    std::string manifest, data = "./preview-data";
    bool open = false, demo = false;
    long frames = -1;
    int width = 1280, height = 720, pages = 0;
    std::string screenshot, keys, caps, toast;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--manifest") && i + 1 < argc) manifest = argv[++i];
        else if (!std::strcmp(argv[i], "--data") && i + 1 < argc) data = argv[++i];
        else if (!std::strcmp(argv[i], "--open")) open = true;
        else if (!std::strcmp(argv[i], "--demo")) demo = true;
        else if (!std::strcmp(argv[i], "--caps") && i + 1 < argc) caps = argv[++i];
        else if (!std::strcmp(argv[i], "--toast") && i + 1 < argc) toast = argv[++i];
        else if (!std::strcmp(argv[i], "--pages") && i + 1 < argc) pages = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--keys") && i + 1 < argc) keys = argv[++i];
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

    std::vector<std::string> pressed;  // --keys
    for (size_t from = 0; from < keys.size();) {
        size_t to = keys.find(',', from);
        if (to == std::string::npos) to = keys.size();
        if (to > from) pressed.push_back(keys.substr(from, to - from));
        from = to + 1;
    }
    PreviewHost host;
    host.demo = demo;
    for (size_t from = 0; from < caps.size();) {
        size_t to = caps.find(',', from);
        if (to == std::string::npos) to = caps.size();
        if (to > from) host.caps.insert(caps.substr(from, to - from));
        from = to + 1;
    }
    if (host.caps.count("all"))
        for (const char* c : {"speed", "pause", "states", "resolution", "widescreen", "language"}) host.caps.insert(c);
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
        // The keys of --pages and --keys, pressed one every four frames as a player would press them.
        const long first = 5, spacing = 4;
        if (n >= first && (n - first) % spacing == 0) {
            const long k = (n - first) / spacing;
            SDL_Keycode key = SDLK_UNKNOWN;
            if (k < pages) {
                key = SDLK_PAGEDOWN;
            } else if (size_t(k - pages) < pressed.size()) {
                key = SDL_GetKeyFromName(pressed[size_t(k - pages)].c_str());
            }
            if (key != SDLK_UNKNOWN) {
                SDL_Event down{};
                down.type = SDL_EVENT_KEY_DOWN;
                down.key.key = key;
                down.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
                down.key.windowID = SDL_GetWindowID(window);
                down.key.timestamp = SDL_GetTicksNS();
                down.key.down = true;
                SDL_PushEvent(&down);
                SDL_Event up = down;
                up.type = SDL_EVENT_KEY_UP;
                up.key.down = false;
                SDL_PushEvent(&up);
            }
        }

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
        if (n == 3 && !toast.empty()) overlay->notify(toast, false);
        overlay->draw(w, h, fps);
        if (!screenshot.empty() && frames >= 0 && n == frames - 1) write_screenshot(screenshot, w, h);
        SDL_GL_SwapWindow(window);
    }

    overlay.reset();  // before the context it draws with
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
