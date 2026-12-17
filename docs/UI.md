# The overlay

`torecomp_overlay` (`src/ui`, alias `torecomp::overlay`) draws one menu over a program's SDL3 window: a navigation on the left, one page of titled cards on the right, a dropdown menu and two confirmation dialogs on top. It follows the Penpot design "overlay" (pages *Fondations*, *Composants*, *Écrans*, *Spécification*): the sizes of the 1920 x 1080 screens, the colour and size tokens, the components (Button, Toggle, Dropdown, Slider, NavItem, Scrollbar, Note...).

It carries no setting of its own. The rows come from the game's `recomplauncher.json` (see [MANIFEST.md](MANIFEST.md)), the same list the launcher shows in its Settings screens, and every change is written to the game's configuration files in place. What only the running program knows (capture, memory card, quick saves, mods, cheats...) the program describes through the [host](#the-host).

## Pages

The navigation has four groups and the Help page; a page is there only when the manifest has a setting for it or the host fills it (Help is always there).

| Group | Page | Id | Filled by |
| --- | --- | --- | --- |
| Display | Video | `video` | manifest (tabs `Display`, `Graphics`) |
| | Speed | `speed` | host, or settings with `page: "speed"` |
| | Capture | `capture` | host, or settings with `page: "capture"` |
| | Audio | `audio` | manifest (tab `Audio`) |
| Controls | Controls | `controls` | manifest (tab `Controls`: bindings, dead zones, controller family) |
| | Language | `language` | settings with `page: "language"` (the game's, and the overlay's own) |
| Data | Memory card | `memory-card` | manifest (tab `Saves`), host |
| | Quick saves | `quick-saves` | host |
| Extras | Mods | `mods` | host |
| | Cheats | `cheats` | host |
| | Game | `game` | manifest (tab `Game`, the default) |
| | Help | `help` | the overlay: keys, where the files are; the host may add sections |

**Restart** (only when `Host::can_restart()`) and **Quit** sit at the foot of the navigation. A click opens a confirmation dialog (Cancel / Restart or Quit); with the keys or the pad they are the last pages of the LB / RB cycle, each a page with one row whose button opens the same dialog. Confirming Quit calls `Host::quit()` and `Overlay::quit_requested()` becomes true; confirming Restart calls `Host::restart()` and closes the overlay.

### Cards and rows

A page is a column of **sections**: a title (a manifest `group`, a host section's `title`) and a **card** of rows separated by dividers. A change of `group` starts a new section; a Bindings setting is always a section of its own (titled by its group, or its label). A row is the label with its `help` underneath at the left, one control at the right; a row is 60 px tall at 1x, more when the text wraps.

| Manifest | Control |
| --- | --- |
| `choices`, style Toggle (two labels, or `control: "toggle"`) | a **Toggle**. The "on" side is the choice that does not read Off / No / Disabled / False; a pair that has none (Windowed / Full screen) is on for the second. |

**Wording of a toggle.** The label says what *on* does, so the switch reads right without the help text: "Full screen", "Remove depth blur", "Widen the view", never a neutral noun ("Window mode", "Depth blur") whose on side could mean either. A setting with more than two states is a dropdown, not a toggle.
| `choices`, any other style (segmented, dropdown) | a **Dropdown** (240 x 40): a click or A opens its menu, Up / Down / A pick, Esc / B / a click outside close it; Left / Right step through the options without opening it |
| `choices` + `dynamic` | the same, over `empty_label` + `Host::list(list)`, refreshed every two seconds while open; a stored name that is no longer listed stays at the end as "name (unavailable)" and choosing it changes nothing |
| `slider` | the **Slider** (track 240 wide) and its value at the right: `format` (`%g`, `%d`, `%.Nf`), or a percentage when the slider says `percent`; Left / Right move by `step`; a mouse drag writes the file at most every 0.1 s and when released |
| `bindings` | one row per action: the action, "Bound to: ..." under it, and one button per slot (**Edit** for a bound name, **Add** for a free slot, up to `bindings.max`) and **Clear**; a **Restore** row when the manifest has `defaults` for the actions (it asks twice: "Click again") |
| `text` | a text field (320 x 40); Enter or leaving the field writes; read-only when a gamepad is connected |
| `when` not satisfied | the row is dim; every control ignores the mouse, Left / Right and A |

When a page has both a keyboard and a gamepad Bindings setting, the gamepad's comes first if a gamepad was connected when the overlay was opened. Pad button names follow `input/glyphs` (read with `Instance::raw("input", "glyphs")`; `GameCube` and `Xbox` show the Xbox names, `Nintendo` and `PlayStation` their own); the file keeps the Xbox names.

A written change calls `Host::changed(setting)`. A refused change (out of range, unknown key name, file not writable...) shows the error from `Instance`, red, over the bottom of the page, exactly as returned.

Opening the overlay re-reads the files (`Instance::reload()`: the launcher may have changed them), forgets what the host said before and puts the focus on the first row; closing flushes a pending slider write.

### Scrolling

When a page is taller than the visible area (768 px at 1x) it scrolls with the wheel, with Up / Down (the focus keeps the focused row in view) and with the pad, and a Scrollbar (6 px) shows the position; a page that fits has none. The header, the navigation and the scrollbar do not move.

## Keys and buttons

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Open / close | F1 | Guide (`Host::take_toggle_request`) |
| Close (or leave a menu / dialog) | Esc | B |
| Move between rows (wraps) | Up / Down | D-pad or left stick |
| Change the value | Left / Right | D-pad or left stick |
| Act (switch, open, press, confirm) | Enter, Space | A |
| Switch page (the navigation's order, Restart and Quit last) | Page Up / Page Down | LB / RB |

The mouse works too: moving over a row focuses it, clicking acts on what is under it, the wheel scrolls. The focus ring (accent border) shows only after a key or the pad was used, not after the mouse moved. On a row with several buttons (bindings, host buttons) Left / Right move between them.

**Rebinding**: Edit / Add (or A on the focused button) asks the host to capture (`begin_capture(pad)`); the row says "Press a key..." in the accent colour and the button "Press...". The captured name replaces that slot (or fills the free one; the same name elsewhere in the action is dropped) and is written with `Instance::set_keys`. Esc cancels, and so does waiting five seconds. Esc cannot be bound.

## Statistics

The `video/stats` key of the main config (the `stats` row of the Video page) picks `off`, `fps` or `detailed`. The overlay then draws a small card at the top left, also while it is closed: the frame rate (`game_fps`); in the detailed view a larger card: the frame rate and frame time (with the runtime's own frame rate in brackets when it differs), the size of the picture drawn and shown, a graph of the last 120 frames (a frame well above the mean in the warning colour), the 1 % low, 0.1 % low and longest frame of the last 1024 frames (measured between the calls to `Overlay::draw`), and the rows the program gives through `Host::stats()` (`HostStats`: processor, graphics card, memory...; a row may carry a bar for a load). The program is asked about four times a second; a program with no figures returns false and the card has only what the overlay measures.

## Language and size

The `overlay/language` key (`en` or `fr`; default `en`) is the language of everything the overlay writes itself: `src/ui/strings.cpp` has the table, one column per language. Texts that come from the manifest are shown in the manifest's language unless the setting carries an `l10n` entry for the overlay's language ([MANIFEST.md](MANIFEST.md)). It is independent of the game's own language and applies at once. The shared fragment has the row (Language page).

The `overlay/scale` key (0.75 to 1.5; default 1) multiplies the size of the panel and of the statistics (Video page, "Overlay size").

## The host

The program implements `torecomp::overlay::Host` (`include/torecomp/overlay/host.h`); every method has a harmless default and a null host is allowed.

- `list(name)`: the items of a `dynamic` list (`audio.devices`, `gamepads`...). `gamepads` is also asked when the overlay opens, to decide the order of the bindings and the text fields' read-only state.
- `changed(setting)`: a setting was written; re-read the files you apply live.
- `begin_capture(pad)`, `capturing()`, `poll_capture(name)`, `cancel_capture()`: rebinding. The name is in the launcher's vocabulary (SDL key names, `A`, `LB`, `D-pad Up`, `Left Stick Up`...). `poll_capture` returns it once. The overlay polls it every frame while it waits. **While `capturing()` is true, `process_event` returns false for the events the capture needs** (key presses for a keyboard capture, gamepad events for a pad capture), so a runtime that hands unconsumed events to its host sees them.
- `set_suspended(bool)`: true while the overlay is visible; the game must then see a controller at rest and no key.
- `take_toggle_request()`: polled in every `draw`, also while closed; true once per press of the Guide button (or a combination).
- `quit()`: the Quit dialog was confirmed. `can_restart()` / `restart()`: the Restart entry and its dialog.
- `pages()`, `sections(page)`, `row_event(page, row, value)`: the pages only the runtime can fill, below.

A host row that keeps state in a config file (the cheats that are on, a play time) writes it with `Instance::set_raw(config, "table/key", toml_value, error)` on `Overlay::instance()`: the same atomic, in-place write as a setting, for a key no setting describes. The host then re-reads the files as it does after `changed`.

### Rows the host fills

`Host::pages()` lists the page ids (`speed`, `capture`, `memory-card`, `quick-saves`, `mods`, `cheats`, `help`... any id of `page_ids()`) the runtime has content for; `Host::sections(page)` returns that page's sections, shown after the manifest's settings of the same page (on Help, between the overlay's own two sections). The overlay asks again every half second and right after a `row_event`, so the rows only describe what is true now and keep no state of their own.

| `HostRow::Kind` | Drawn as | `row_event` value |
| --- | --- | --- |
| `Info` | `value` at the right, muted (a status, a path, a date) | - |
| `Buttons` | one button per `buttons` entry; `value` is shown before them (a key: `F12`); `confirm` makes the first click arm the button ("Click again"), `danger` colours it | the index of the button |
| `Toggle` | a Toggle, `on` | 0 or 1 |
| `Choice` | a Dropdown over `items`, `index` selected | the new index |
| `Text` | a text field (320 x 40) holding `value`, `hint` greyed when it is empty; Enter or leaving the field confirms; read-only with a pad | `Host::row_text(page, row, text)` |

`enabled = false` dims a row. A `HostSection` has a `title`, `rows`, a `note` and `first` (before the manifest's settings of the page instead of after them: the actions the player comes for, such as "Take a screenshot"). The `note` is a paragraph under the card, or alone when there are no rows: an empty state such as "No code for this game". Examples: quick saves are three `Buttons` rows (`Save`, `Load`) and a `Toggle` for the rewind buffer; mods are one `Toggle` per mod with the version and author in `help`; capture is a `Buttons` row per action with its key in `value`.

## Embedding it in a runtime

1. Create the window and make its OpenGL 3.3 context current, then `Overlay::create(window, options, error)`: `options.manifest_path` is the game's `recomplauncher.json`, `options.paths` fills the placeholders (`{data}`, `{install}`, `{home}`, `{documents}`, `{local}`, `{config}`), `options.host` is yours. One overlay per process (ImGui's context is global).
2. Give **every** SDL event to `process_event` first; when it returns true, do not handle the event yourself.
3. Each frame, after the game's picture and before `SDL_GL_SwapWindow`, call `draw(width, height, game_fps)`. It changes OpenGL state through ImGui's backend and restores it.
4. Suspend the game's input while `visible()` (do it in `Host::set_suspended`). Quit when `quit_requested()`.
5. Destroy the overlay (`reset()`) before the context.

`tools/overlay_preview` is a complete example (window, host, loop): `overlay_preview --manifest recomplauncher.json --data DIR --open`. `--demo` fills the host pages with sample rows (so every page of the design can be looked at), `--pages K` and `--keys Down,Return,...` press keys, `--screenshot FILE` writes the last frame (a binary PPM), `--size WxH` sets the window. Not run by ctest.

## The look

Everything is drawn with Dear ImGui's draw lists (`src/ui/theme.cpp`); no picture, font or sound of any game is used.

- **Scale**: the panel is 1240 x 880 at 1x (a 1920 x 1080 screen) and follows the window height, never below 0.8x unless the window is too small to hold it (then it shrinks to fit), times the player's `overlay/scale`.
- **Text**: Source Sans 3 Regular and Semibold (SIL OFL 1.1, subset to the Latin alphabets and renamed "Overlay Sans", as the licence asks of a modified version; embedded at configure time; ship `src/ui/assets/OFL.txt` with the binaries, and Dear ImGui's `LICENSE.txt`, whose path is in the CMake cache variable `TOREC_IMGUI_LICENSE`).
- **Icons**: [Lucide](https://lucide.dev) (ISC), the 15 glyphs the overlay draws (monitor, fast-forward, camera, volume-2, gamepad-2, globe, card-sim, save, package, wand-sparkles, circle-question-mark, rotate-ccw, log-out, chevron-down, keyboard) subset from its icon font into `src/ui/assets/OverlayIcons.ttf`; ship `src/ui/assets/LICENSE-lucide.txt` with the binaries. A new icon is one more codepoint in the subset and one entry in `theme::Icon`. (The subset also has `keyboard`, for the pictogram of the bindings; it was cut from Lucide's font with fontTools after dropping the font's GSUB table, which fontTools cannot read.)
- **Transitions**: none; values change at once.

### Recolouring

`Overlay::set_palette(Palette)` replaces the colours (RGBA, 0 to 1); `default_palette()` is the design's. Only the colours are configurable, the shapes, sizes and fonts are fixed.

| Field | Token | Used for |
| --- | --- | --- |
| `bg` | `color.bg` | the page, dialogs |
| `surface` | `color.surface` | the navigation, the cards (at 50 %) |
| `surface_raised` | `color.surface-raised` | buttons, dropdowns, switches that are off, slider tracks |
| `border` | `color.border` | fine lines |
| `text`, `text_muted` | `color.text`, `color.text-muted` | text, secondary text |
| `accent` | `color.accent` | focus, switches that are on, slider fills, primary buttons |
| `accent_selected` | `color.accent-selected` | the current page, the highlighted option |
| `danger`, `danger_bg` | `color.danger`, `color.danger-bg` | Quit, errors |
| `warning`, `on_accent` | `color.warning`, `color.on-accent` | (reserved), text on accent / danger buttons |

```cpp
torecomp::overlay::Palette p = torecomp::overlay::default_palette();
p.accent[0] = 0.9f; p.accent[1] = 0.5f; p.accent[2] = 0.2f;  // an orange accent
overlay->set_palette(p);
```

## Building

`-DTOREC_FETCH_SDL3=ON` builds SDL3 (release-3.2.28) with FetchContent; otherwise `find_package(SDL3 CONFIG)` then pkg-config `sdl3` are tried. Dear ImGui (v1.92.5) is fetched and built as the private static library `torecomp_imgui`, with its own OpenGL loader, so no GL library is linked at build time. `-DTOREC_OVERLAY_UI=OFF` builds only the core.
