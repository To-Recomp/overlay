// SPDX-License-Identifier: MIT
//
// What the overlay needs from the program it runs in. The overlay draws and edits the configuration; the program (a
// recomp runtime for any console) owns the devices: it lists them, captures a key for a rebinding, and re-reads its
// configuration files when told they changed. All calls come from the thread that presents frames.
#pragma once

#include <string>
#include <vector>

#include "torecomp/overlay/model.h"

namespace torecomp::overlay {

// What a runtime shows on the pages that only it can fill: the speed, capture, memory card, quick saves, mods and cheats
// pages (and any other page, next to the manifest's settings). A page is a list of sections; a section is a titled card
// of rows. The host builds them from its live state and the overlay asks again every half second and after each
// `row_event`, so a row is never more than a description of what is true now.
struct HostRow {
    enum class Kind {
        Info,     // `value` shown at the right (a status, a path, a date); nothing to do
        Buttons,  // one button per `buttons` entry at the right
        Toggle,   // a switch, `on`
        Choice,   // a dropdown over `items`, `index` selected
        Text,     // a text field holding `value`; the player's change goes to `row_text` (Enter or leaving the field)
    };
    Kind kind = Kind::Info;
    std::string id;     // what `row_event` gets back; unique within the page
    std::string label;
    std::string hint;   // Text: what an empty field shows, greyed (an example of what to type)
    std::string help;   // the line under the label (a key hint, a date, a warning...)
    std::string value;  // Info: the text; Buttons: shown before the buttons (a key: "F12"); Text: what the field holds
    bool on = false;
    int index = 0;
    std::vector<std::string> items;
    std::vector<std::string> buttons;
    bool enabled = true;
    bool confirm = false;  // Buttons: the first click only arms the button ("Click again"), the second one acts
    bool danger = false;   // Buttons: drawn in the danger colour
};

struct HostSection {
    std::string title;
    std::string note;  // a paragraph under the card (an explanation, an empty state); may be all there is
    std::vector<HostRow> rows;
    bool first = false;  // shown before the manifest's settings of the page (actions the player comes for) instead of after them
};

// What a runtime adds to the detailed statistics, next to what the overlay measures itself (the frame rate, the frame time, the graph of the last frames and the
// lowest frame rates): the rate of its own frames when the pictures shown are more than that, the size of the picture it draws, and rows of figures (the load of
// the processor and the graphics card, the memory...). The texts are in the overlay's language: the host writes them.
struct HostStat {
    std::string label;
    std::string value;
    float fraction = -1.0f;  // 0..1: a bar under the row (a load); negative: none
};

struct HostStats {
    double game_fps = 0.0;  // the runtime's own frames a second; 0 = same as the pictures shown
    std::string render;     // "2560x2112 > 3440x1440": what is drawn, then what the window shows; empty = not shown
    std::vector<HostStat> rows;
};

class Host {
public:
    virtual ~Host() = default;

    // The pages (ids of page_ids(): "speed", "capture", "quick-saves", "mods", "cheats"...) this runtime fills with
    // `sections()`. A page with no setting in the manifest and no id here is not shown.
    virtual std::vector<std::string> pages() { return {}; }
    // The sections of one of those pages, after the manifest's settings of the same page.
    virtual std::vector<HostSection> sections(const std::string& /*page*/) { return {}; }
    // The player typed into a Text row and confirmed it.
    virtual void row_text(const std::string& /*page*/, const std::string& /*row*/, const std::string& /*text*/) {}
    // The player acted on a row: Toggle 0 / 1, Choice the new index, Buttons the index of the button pressed.
    virtual void row_event(const std::string& /*page*/, const std::string& /*row*/, int /*value*/) {}

    // The Restart entry of the navigation exists only when the program can start the game over; `restart()` does it.
    virtual bool can_restart() { return false; }
    virtual void restart() {}

    // The items of a dynamic list (`Dynamic::list`): "audio.devices", "gamepads"... Empty when unknown.
    virtual std::vector<std::string> list(const std::string& /*name*/) { return {}; }

    // A setting was written: the program re-reads the files it applies live (volume, window mode, bindings...).
    virtual void changed(const Setting& /*setting*/) {}

    // Rebinding. begin_capture(false) waits for the next key, begin_capture(true) for the next gamepad button or stick
    // movement; poll_capture returns the name once, in the launcher's vocabulary (SDL key names; "A", "LB", "D-pad Up",
    // "Left Stick Up"...). Escape on the keyboard abandons a capture. Names the program keeps for itself are refused by
    // the program's own parser when the file is read; the overlay shows the message returned by changed().
    virtual void begin_capture(bool /*pad*/) {}
    virtual bool capturing() { return false; }
    virtual bool poll_capture(std::string& /*name*/) { return false; }
    virtual void cancel_capture() {}

    // While the overlay is open the game must see a controller at rest.
    virtual void set_suspended(bool /*suspended*/) {}

    // The pad's Guide button (or a combination) was pressed since the last call: toggles the overlay.
    virtual bool take_toggle_request() { return false; }

    // The detailed statistics ask for the runtime's figures about four times a second while they are shown; false = it has none.
    virtual bool stats(HostStats& /*out*/) { return false; }

    // Quit page: the user asked to end the program.
    virtual void quit() {}
};

}  // namespace torecomp::overlay
