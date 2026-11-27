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

class Host {
public:
    virtual ~Host() = default;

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

    // Quit page: the user asked to end the program.
    virtual void quit() {}
};

}  // namespace torecomp::overlay
