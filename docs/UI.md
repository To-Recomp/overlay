# The overlay

`torecomp_overlay` (`src/ui`, alias `torecomp::overlay`) draws one menu over a program's SDL3 window, in the style of the option screen of Tales of Vesperia. It carries no setting of its own: the pages and rows come from the game's `recomplauncher.json` (see [MANIFEST.md](MANIFEST.md)), the same list the launcher shows in its Settings screens, and every change is written to the game's configuration files in place.

## What it shows

Tabs, in this order: **Display, Graphics, Audio, Controls, Saves, Game**, each only if the manifest has at least one setting the overlay can edit (a setting with `in: "args"` is a command-line option, the launcher's business). Then two pages of the overlay's own:

- **Help**: the keys and buttons below, and where the configuration files are (the manifest's `config` paths, `{data}`, `{install}`... filled in; the first path that exists).
- **Quit**: a note and a two-step "Quit the game" row (click or press A twice within four seconds). It calls `Host::quit()` and `Overlay::quit_requested()` becomes true.

Every setting of the page is shown from the start: the overlay has no "advanced options" switch (the manifest's `advanced` flag is for the launcher). A change of `group` draws a small heading (spaced dim capitals; it cannot be focused). The `help` of the focused setting replaces the key hints in the bottom bar.

### Rows from the manifest

| Manifest | Row |
| --- | --- |
| `choices`, style Toggle (two labels, or `control: "toggle"`) | the two labels side by side, the current one lit; a pair "Off, On" is drawn "On Off" |
| `choices`, style Segmented (up to three short labels, or `control: "segmented"`) | the labels side by side, the current one lit; Left / Right move and wrap, A moves forward |
| `choices`, style Dropdown | `< value >`; Left / Right step (wrapping), A forward |
| `choices` + `dynamic` | `< value >` over `empty_label` + `Host::list(list)`, refreshed every two seconds while shown; a stored name that is no longer listed stays at the end as "name (unavailable)" and choosing it changes nothing |
| `slider` | the slider, its value drawn with `format` (`%g`, `%d`, `%.Nf`); Left / Right move by `step`; a mouse drag writes the file at most every 0.1 s and when released |
| `bindings` | a header ("Primary", "Secondary"...) and one row per action: up to `bindings.max` chips (`-` when empty) and **Clear**; a **Restore defaults** two-step row when the manifest has `defaults` for the actions |
| `text` | a text field; Enter or leaving the field writes; read-only when a gamepad is connected |
| `when` not satisfied | the row is dim; Left / Right / A do nothing |

When a page has both a keyboard and a gamepad Bindings setting, the gamepad's comes first if a gamepad was connected when the overlay was opened. Pad button names follow `input/glyphs` (read with `Instance::raw("input", "glyphs")`; `GameCube` and `Xbox` show the Xbox names, `Nintendo` and `PlayStation` their own); the file keeps the Xbox names.

A written change calls `Host::changed(setting)`. A refused change (out of range, unknown key name, file not writable...) shows the error from `Instance`, red, above the bottom bar, exactly as returned. When the manifest's `video/stats` is `"fps"` a frame-rate counter is drawn at the top left, also with the overlay closed.

## Keys and buttons

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Open / close | F1 | Guide (`Host::take_toggle_request`) |
| Close | Esc | B |
| Move between rows (wraps) | Up / Down | D-pad or left stick |
| Change the value | Left / Right | D-pad or left stick |
| Act (switch, capture, clear, confirm) | Enter, Space | A |
| Switch page | Page Up / Page Down | LB / RB |

The mouse works too: moving over a row focuses it, clicking acts on what is under it, the wheel scrolls. On a page without rows Up / Down scroll. On a bindings row Left / Right move between the chips and Clear.

**Rebinding**: A (or a click) on a chip asks the host to capture (`begin_capture(pad)`); the chip shows "Press...". The captured name replaces that chip (or fills the empty one; the same name elsewhere in the action is dropped) and is written with `Instance::set_keys`. Esc cancels, and so does waiting five seconds. Esc cannot be bound.

Opening the overlay re-reads the files (`Instance::reload()`: the launcher may have changed them) and puts the focus on the first row; closing flushes a pending slider write.

## The host

The program implements `torecomp::overlay::Host` (`include/torecomp/overlay/host.h`); every method has a harmless default and a null host is allowed.

- `list(name)`: the items of a `dynamic` list (`audio.devices`, `gamepads`...). `gamepads` is also asked when the overlay opens, to decide the order of the bindings and the text fields' read-only state.
- `changed(setting)`: a setting was written; re-read the files you apply live.
- `begin_capture(pad)`, `capturing()`, `poll_capture(name)`, `cancel_capture()`: rebinding. The name is in the launcher's vocabulary (SDL key names, `A`, `LB`, `D-pad Up`, `Left Stick Up`...). `poll_capture` returns it once. The overlay polls it every frame while it waits. **While `capturing()` is true, `process_event` returns false for the events the capture needs** (key presses for a keyboard capture, gamepad events for a pad capture), so a runtime that hands unconsumed events to its host sees them.
- `set_suspended(bool)`: true while the overlay is visible; the game must then see a controller at rest and no key.
- `take_toggle_request()`: polled in every `draw`, also while closed; true once per press of the Guide button (or a combination).
- `quit()`: the Quit page was confirmed.

All calls come from the thread that presents frames.

## Embedding it in a runtime

1. Create the window and make its OpenGL 3.3 context current, then `Overlay::create(window, options, error)`: `options.manifest_path` is the game's `recomplauncher.json`, `options.paths` fills the placeholders (`{data}`, `{install}`, `{home}`, `{documents}`, `{local}`, `{config}`), `options.host` is yours. One overlay per process (ImGui's context is global).
2. Give **every** SDL event to `process_event` first; when it returns true, do not handle the event yourself.
3. Each frame, after the game's picture and before `SDL_GL_SwapWindow`, call `draw(width, height, game_fps)`. It changes OpenGL state through ImGui's backend and restores it.
4. Suspend the game's input while `visible()` (do it in `Host::set_suspended`). Quit when `quit_requested()`.
5. Destroy the overlay (`reset()`) before the context.

`tools/overlay_preview` is a complete example (window, host, loop): `overlay_preview --manifest recomplauncher.json --data DIR --open`.

## The look

Everything is drawn procedurally: a brown dusk with drifting golden specks, the title with a spiral and a glowing line, rows as bars of translucent amber between two fine light lines with a dot at each end, a glowing feather on the focused row, a bar along the bottom (purple to green) with the hints, white text with a dark shadow. No picture, font or sound of any game is used. The interface follows the window height (1x at 720 px, 0.75x to 3x). The font is Cabin (SIL Open Font License 1.1, `src/ui/assets/OFL.txt`), embedded in the library at configure time; ship `OFL.txt` with the binaries, and Dear ImGui's `LICENSE.txt` (its path is in the CMake cache variable `TOREC_IMGUI_LICENSE`).

### Recolouring

`Overlay::set_palette(Palette)` replaces the six colours (RGBA, 0 to 1); `default_palette()` is the Vesperia one. Only the colours are configurable, the shapes and the font are fixed.

```cpp
torecomp::overlay::Palette p = torecomp::overlay::default_palette();
p.highlight[0] = 0.5f; p.highlight[1] = 0.8f; p.highlight[2] = 1.0f;  // a blue selection
overlay->set_palette(p);
```

| Field | Used for |
| --- | --- |
| `panel_top`, `panel_bottom` | tab and field backgrounds |
| `frame` | borders, glow, slider tracks |
| `highlight` | the lit value, check marks, the focused chip, sliders |
| `text`, `text_dim` | text, secondary text |

## Building

`-DTOREC_FETCH_SDL3=ON` builds SDL3 (release-3.2.28) with FetchContent; otherwise `find_package(SDL3 CONFIG)` then pkg-config `sdl3` are tried. Dear ImGui (v1.92.5) is fetched and built as the private static library `torecomp_imgui`, with its own OpenGL loader, so no GL library is linked at build time. `-DTOREC_OVERLAY_UI=OFF` builds only the core.
