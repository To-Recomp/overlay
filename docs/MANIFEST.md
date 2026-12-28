# The manifest the overlay reads

The overlay carries no setting of its own. What it shows and what it lets the player change comes from the `config` and `settings` parts of the game's `recomplauncher.json`: the format of the To-Recomp launcher (`launcher/docs/settings-manifest.md`, itself RecompLauncher's format plus a few extensions). The launcher builds its Settings screens from the same file, so both show the same list and edit the same files. Everything else in the manifest (`inputs`, `start`, `prepare`, `saves`, `name`...) is not the overlay's business and is ignored, like any field it does not know.

Code: `Manifest::parse` (`src/core/manifest.cpp`) reads it, `Instance` (`src/core/instance.cpp`) resolves it against the files. The rules below are the ones those two implement.

## Shape

```json
{
  "config": [
    { "id": "main",  "format": "toml", "file": "{data}/settings.toml" },
    { "id": "input", "format": "toml", "file": "{data}/input.toml" }
  ],
  "groups": [ { "id": "Tweaks", "advanced": true } ],
  "settings": [
    { "id": "vsync", "label": "V-Sync", "tab": "Display", "group": "Window",
      "choices": [ { "label": "Off", "set": { "video/vsync": "false" } },
                   { "label": "On",  "set": { "video/vsync": "true" } } ],
      "defaults": { "video/vsync": "true" } }
  ]
}
```

### `config`: the files

| Field | Meaning |
| --- | --- |
| `id` | Name settings refer to with `in`. Default `main`. Unique. |
| `file` | A path, or a list of `{ "path": ..., "if": ... }`. The overlay keeps the paths and ignores `if`: the file is the **first listed path whose folder exists**, else the first path that can be resolved. A missing file is an empty one; the first write creates it (and its folder). |
| `format` | `toml` or `json`. Optional when the first path ends in `.toml` or `.json`. `ini` is refused ("the `ini` format isn't supported yet"). |

Placeholders in a path: `{data}` (the game's data folder), `{install}`, `{home}`, `{documents}`, `{local}`, `{config}`. The program fills them in `Paths` (`include/torecomp/overlay/instance.h`). A placeholder with no value, or any other `{...}`, makes that config unavailable: its settings show their defaults and refuse writes, with the reason as the message.

### `settings`: the rows

| Field | Meaning |
| --- | --- |
| `id` | Unique, not empty. |
| `label`, `help` | The row's name and its explanation. `label` is required. |
| `tab` | The launcher's tab: `Display`, `Graphics`, `Audio`, `Controls`, `Saves` or `Game` (default). The overlay maps it to one of its pages (`page`, below). |
| `page` | Extension, ignored by the launcher: the overlay's page for the row, one of `video`, `speed`, `capture`, `audio`, `controls`, `language`, `memory-card`, `quick-saves`, `mods`, `cheats`, `game`. Without it the tab decides: `Display` and `Graphics` are `video`, `Audio` is `audio`, `Controls` is `controls`, `Saves` is `memory-card`, `Game` is `game`. |
| `group` | The title of the card the row is in (a run of rows with the same group is one card). |
| `l10n` | Extension, ignored by the launcher: the row's texts in other languages, `{ "fr": { "label": ..., "help": ..., "group": ..., "choices": [...], "actions": [...], "empty_label": ... } }`. Every member is optional; the overlay shows them when its language (`overlay/language`) is that one and falls back to the manifest's own text for what is missing. `choices` has one label per choice and `actions` one label per binding action, in order. |
| `advanced` | For the launcher: hidden until its "advanced options" are shown. The overlay ignores it and shows every setting. Also true when `group` is listed in the top-level `groups` with `"advanced": true`. |
| `requires` | Extension, ignored by the launcher: a host capability name, or a list of them (`"requires": "states"`). The overlay shows the row only when the host's `Host::supports(name)` is true for every one; without a host nothing that requires anything is shown. Rows without `requires` are always shown. The names the shipped fragments use are in "Emulation fragment" below. |
| `in` | The `config` id the keys belong to (default `main`), or `"args"` (command line: the launcher remembers the value; the overlay shows nothing for it and refuses to write it). |
| `when` | `{ "table/key": "value" }`: the row is greyed out and refuses changes unless every key currently has that value. The value is looked up like any other: the file, else a `defaults` entry of the same config. |
| `defaults` | `{ "table/key": value }`: what a key means when the file lacks it. |
| `control` | For `choices` only: `toggle` (exactly two choices), `segmented` or `dropdown`; overrides the automatic style. |
| one of `choices`, `slider`, `bindings`, `text` | The kind of control. **Exactly one.** The overlay's `dynamic` extension (below) replaces it in the overlay and rides along with `text` for the launcher. |

`defaults`, `when` and the `set` of a choice take a string, a number or a boolean; all are kept as text (`true` -> `"true"`, `0.5` -> `"0.5"`). A TOML string value is therefore written with its quotes: `"video/aspect": "\"fit\""`.

### Keys

A key is `table/key`: `video/vsync` is `vsync` in `[video]`. More parts nest (`a/b/key` is `key` in `[a.b]`, or three nested objects in JSON). A key without `/` is top level. A key that is not a plain word (`key.cross`) is written quoted (`"key.cross" = ...`) so that the file does not read it as a dotted key; if the file already has the key (quoted or not) it is edited in place in the file's own spelling.

### Controls

| Control | Manifest | Reads | Writes |
| --- | --- | --- | --- |
| Choices | `choices`: `[ { "label", "set": { key: value, ... } } ]` | the first choice whose every `set` key equals the file's value (else the `defaults`); `Value::choice` is -1 when none matches, and `Value::text` then holds what the first key of the first choice contains | every key of the chosen `set`, nothing else |
| Slider | `slider`: `{ key, min, max, step, format }` | the number at `key` (else the default, else `min`) | the value rounded to the step grid (`min + n * step`), held to `max`, written with `format` |
| Bindings | `bindings`: `{ separator, max, names, actions: [ { label, key, pad } ] }` | for each action the names at its `key`, split by `separator` (an array of strings is read too) | one action's names joined by `separator`, as a string |
| Text | `text`: `{ key }` | the string at `key` | the string |
| Dynamic | `dynamic`: `{ list, key, empty_label }` (extension, below) | the string at `key` | the chosen item as a string |

Choice **styles** when `control` is not given: two choices labelled Off/On, No/Yes, Disabled/Enabled or False/True (case does not matter, in that order) are a **toggle**; up to three choices of at most 14 characters are **segmented** (side by side); anything else is a **dropdown**.

Value comparison (choices, `when`): both sides lose their TOML quotes (`"fit"`, `'fit'` and `fit` agree) and numbers compare as numbers (`1` and `1.0` agree); everything else is compared as text.

`slider.format` is `%g` (the shortest text that reads back the same, the default), `%d` (rounded) or `%.Nf` (`N` up to 10). `step` defaults to `0.01`, must be above 0; `min` must be below `max`. `slider.percent` (extension, default false): the overlay shows the value times 100 with a "%" (`0.5` reads `50%`); the file still holds the number.

`bindings.separator` defaults to `|`, `max` (names per action, at least 1) to `2`. `names` maps the **launcher's vocabulary** (what the host's capture returns and what the overlay shows: SDL key names, `Shift`, `Ctrl`, `Page Up`; pad `A`, `LB`, `D-pad Up`...) to **the file's own spelling** (`"Shift": "Left Shift"`): reading applies it in reverse, writing forward. `pad: true` marks an action that takes gamepad inputs rather than keys (the overlay captures from the pad for it).

### The `dynamic` extension

```json
{ "id": "device", "label": "Output device", "tab": "Audio",
  "text": { "key": "audio/device" },
  "dynamic": { "list": "audio.devices", "key": "audio/device", "empty_label": "System default" },
  "defaults": { "audio/device": "\"\"" } }
```

A list only the running program knows (audio devices, gamepads). The overlay asks `Host::list("audio.devices")` and shows `empty_label` (default `Default`) followed by the items; picking one writes its name as a string to `key`, the empty entry writes `""`. A `dynamic` setting is ControlKind::Choices with `Setting::dynamic` set, cannot be `in: "args"`, and cannot have `choices`, `slider` or `bindings`.

**A `dynamic` setting must also carry a control the launcher knows: `text` with the same key** (as above). The launcher's `manifest.rs` ignores `dynamic` and rejects the whole manifest for a setting without exactly one of `choices`/`slider`/`bindings`/`text`; with `text` it shows a free-text field holding the device name, which is fine. The overlay prefers `dynamic`: it draws the list and ignores the `text` part (`Setting::text_key` is still filled, but `set_text` is refused on such a setting). `dynamic` alone is accepted by the overlay, but **the launcher then rejects the manifest**.

## Validation

`Manifest::parse` refuses the whole manifest, naming the setting, when: a setting id is empty or declared twice; a config id is declared twice; a setting has none or several of `choices`/`slider`/`bindings`/`text` (a `dynamic` setting may add `text` but not the others); its `tab` or `page` is unknown; its `l10n` is not an object of objects whose `choices` are strings; its `in` is not a declared config or `args`; `choices` is empty, a choice has no `set` (or has one in `args`), `control` is unknown, `toggle` without exactly two choices, or `control` on anything but `choices`; a slider has `min >= max`, `step <= 0`, a `format` other than the three, or no `key`; a text has no `key`; `bindings.actions` is empty, `bindings.max` is below 1, the separator is empty, or bindings go in `args`; a `defaults`/`when`/`set` value is not a string, number or boolean; `dynamic` lacks `list` or `key`; a config is `ini`, has an unknown `format`, no `file`, or no way to tell toml from json. Fields of the wrong type are refused the same way; fields it does not know are ignored.

**`icon`** (extension, bindings only): `"keyboard"` or `"gamepad"`, the device the setting's inputs are for. Bindings settings with an `icon` that share a `group` are shown as one list, **one row a control**: the controls are matched by their English `label` (the first setting's order, then the extra ones of the next), and on the row each device has **one button** showing its input (several, if the file holds several, shown together), with the device's pictogram (Lucide) before it. A click waits for the next input, which replaces what was there (Esc cancels); a right click clears it; one Restore button restores the whole group. A control only some devices have (the speed shortcuts have no pad screenshot button) has just their buttons. Any other `icon` value, or `icon` on another kind of setting, refuses the manifest. Bindings without an `icon` keep their own section (one row a control with Edit / Add / Clear).

**`choices[].warning`** (extension): a text shown under the row, in the warning colour, while that choice is the current one (`l10n.<lang>.warnings` translates them, one entry per choice, empty = none). The shipped `aspect` setting uses it for the experimental widescreen choices.

The settings of one `group` on a page are shown together in one card, the groups in the order they first appear in the manifest (so the fragments can interleave them); a setting with no group is alone.

Key names of bindings are **not** validated by the overlay (the launcher checks them against its own vocabulary): the host captures what it supports, and the program's own parser refuses what it does not take when it re-reads the file.

`Instance` refuses a change (returns false with a message, writes nothing, does not bump `generation()`) when: the setting does not hold its `when`; it is `in: "args"`; its config is unavailable (unknown placeholder, unreadable or invalid file); a choice index does not exist; a number is not finite or outside `min..max`; a text is longer than 256 characters or contains a control character; a bindings change has more than `max` names, an empty name, a name containing the separator, the same name twice, or an action the setting does not have; a TOML value of a choice is not valid TOML.

## How the launcher and the overlay share the files

- **Same description, same files.** Both resolve the same `config` entries against the same data folder and edit only the keys of the setting being changed. TOML is edited **in place**: comments, blank lines, order, line endings (CRLF stays CRLF) and unknown keys are kept; a changed value keeps its trailing comment. JSON is parsed and written back pretty-printed (key order kept, 2-space indent).
- **Atomic writes.** A write goes to `file.tmp` next to the file and is renamed over it; a reader never sees half a file. Every write re-reads the file first, so what the launcher changed since the overlay last looked is kept.
- **Picking up the other's changes.** `Instance::reload()` re-reads the files and returns true when a value the settings show changed; `generation()` goes up on every write and on such a reload, so the overlay (and the program) can tell when to redraw or re-apply.
- **What the program applies.** The overlay only edits files. After a write it calls `Host::changed(setting)`; the program re-reads the keys it applies live. The program reads the same files at start.

## Fragments: what every game shares

`packaging/settings-manifest.json` is the console-agnostic part every To-Recomp game shows: the `config` ids `main` (`{data}/settings.toml`) and `input` (`{data}/input.toml`), and the settings

| id | page (tab) | key (config) | notes |
| --- | --- | --- | --- |
| `aspect` | video (Display) | `video/aspect` (main) | `fit`, `stretch`, `widescreen16x9`, `widescreen21x9` (more scene at the sides, with a warning: experimental), `wide16x9`, `wide21x9` (stretched) |
| `fullscreen` | video (Display) | `video/fullscreen` (main) | toggle |
| `vsync` | video (Display) | `video/vsync` (main) | toggle |
| `stats` | video (Display) | `video/stats` (main) | `off`, `fps`, `detailed` |
| `overlay_scale` | video (Display) | `overlay/scale` (main) | 0.75..1.5, step 0.05, `percent` |
| `volume` | audio (Audio) | `audio/volume` (main) | 0..1, step 0.05, `percent` |
| `device` | audio (Audio) | `audio/device` (main) | `dynamic`, list `audio.devices` |
| `glyphs` | controls (Controls) | `glyphs` (input) | `GameCube`, `Xbox`, `Nintendo`, `PlayStation` |
| `stick_deadzone` | controls (Controls) | `stick_deadzone` (input) | advanced; 0..0.5, step 0.01, `percent` |
| `overlay_language` | language (Controls) | `overlay/language` (main) | `en`, `fr` |

Every setting of the fragments carries its French text in `l10n`.

### The features fragment

`packaging/features-manifest.json` is the other console-agnostic fragment: the options of what a runtime does for the player besides
running the game. A game merges it when its runtime implements them (gcrecomp: `docs/FEATURES.md` there); the settings are plain keys
of the `main` config, with French texts, and the rows that start actions (take a screenshot, export a save) are the runtime's, through
`Host::sections`.

| id | page | key (main) | notes |
| --- | --- | --- | --- |
| `speed_fast`, `speed_slow` | speed | `speed/fast`, `speed/slow` | x2..x8, x0.5..x0.1 |
| `speed_audio` | speed | `speed/audio` | toggle |
| `shortcuts_keys`, `shortcuts_pad` | controls | `speed/fast_key`, `speed/slow_key`, `capture/screenshot_key`, `capture/video_key`, `overlay/key`; `speed/fast_pad`, `speed/slow_pad`, `overlay/pad` | bindings (one block a device, with its pictogram), group `Shortcuts` |
| `capture_quality` | capture | `capture/video_crf` | 28 / 23 / 18 |
| `capture_screenshot_dir`, `capture_video_dir`, `capture_ffmpeg` | capture | `capture/screenshot_dir`, `capture/video_dir`, `capture/ffmpeg` | text; empty folder = the runtime's default |
| `card_copies` | memory-card | `memory_card/copies` | backups kept |
| `card_import_dir`, `card_export_dir` | memory-card | `memory_card/import_dir`, `memory_card/export_dir` | text |
| `cheats_folder` | cheats | `cheats/folder` | text |

**Bindings belong to each platform.** A platform's runtime ships its own `bindings` setting(s) with its own actions (a GameCube pad has Z and a C-stick, a PS2 pad has L2 and R3...), in the `input` config, as a second fragment next to it. `packaging/bindings-gamecube.json` is the GameCube one, for gcrecomp and tos-recomp: a `settings` array with `keyboard` and `gamepad` (`bindings-xbox360.json` is the Xbox 360 one; GameCube has 20 and 12 actions, with their defaults and the `names` table that maps the launcher's `Shift`, `Ctrl`, `Alt`, `Page Up`, `Page Down`, `Caps Lock` to SDL's). It has no `config` of its own: it needs the `input` config of the shared fragment.

### The emulation fragment

`packaging/emulation-manifest.json` is for the players that run a console game in an emulator or recompiled runtime (SFC, GBA, PS1, PSP). It has no `config`: its settings write to the `main` config (`{data}/settings.toml`). Every row carries `requires`, so a player shows exactly the ones its `Host::supports` declares (`include/torecomp/overlay/host.h`, namespace `capability`). The launcher knows nothing about capabilities and shows every row of the manifest it is given: a game's `recomplauncher.json` therefore leaves out (`tools/sync-manifest.py --skip ID`) the rows its runtime cannot honour.

| id | capability | page | key | values (default first) |
| --- | --- | --- | --- | --- |
| `emu_speed` | `speed` | speed | `emulation/speed` | `1`, `2`, `4` |
| `emu_pause` | `pause` | speed | `emulation/pause_in_menu` | `true`, `false` |
| `emu_resolution` | `resolution` | video | `video/resolution` | `1`..`4` (internal render scale) |
| `emu_aspect` | `widescreen` | video | `video/aspect` | `"original"`, `"wide"` |
| `emu_state_slot` | `states` | quick-saves | `emulation/state_slot` | `1`..`4` |
| `emu_language` | `language` | language | `game/language` | `""` (the game decides), `"en"`, `"de"`, `"fr"`, `"it"`, `"es"` |
| `emu_speed_keys`, `emu_speed_pad` | `speed` | controls | `keys/fast_forward` (`Tab`), `pad/fast_forward` (none) | hold; runs at 4x |
| `emu_states_keys`, `emu_states_pad` | `states` | controls | `keys/state_save` (`F5`), `keys/state_load` (`F7`), `pad/state_save`, `pad/state_load` (none) | |

The defaults are the fragment's `defaults`: a runtime must apply the same ones when the key is absent. The two `Shortcuts` settings of each device share one list (one column a device).

What the overlay itself does with them, beyond editing the keys:

- **Pause.** While the menu is open and `emulation/pause_in_menu` is not `false` (absent = on) the overlay calls `Host::set_paused(true)` (and `false` when it closes or the player turns the setting off with the menu open); `Overlay::paused()` says the same. Only when the host supports `pause`.
- **Save states.** When the host supports `states` the Quick saves page gets a "Save states" card of the overlay's own: "Save state" and "Load state" rows acting on the slot of `emulation/state_slot` (1 when absent), the slot's date from `Host::state_info`, the outcome (`StateResult::message`, in the overlay's language) shown at the foot of the page, in the error colour when `ok` is false. Overwriting a used slot asks for a second click.
- **Messages.** `Overlay::notify(text, error)` (same thread as `draw`) puts a message of the host's own (a state saved or refused by its hotkey) in that line when the menu is open, else as a toast over the game for about 2.5 seconds.
- A `bindings` row of a group with one `icon` per device is one column a device even when several settings (here: speed controls and state controls) share the icon.

### `tools/sync-manifest.py`

```
tools/sync-manifest.py MANIFEST.json --fragment packaging/settings-manifest.json \
                       [--fragment packaging/bindings-gamecube.json]... [--keep ID]... [--skip ID]... [--check]
```

Merges the fragments into a game's manifest: the fragments' `config` and `settings` entries first, in the fragments' order (an entry with the same `id` in the game's manifest is replaced), the game's own entries after them in their order. Nothing else in the manifest is touched. The file is written with 2-space indent, UTF-8, a final newline. `--skip ID` (repeatable) leaves that fragment entry out, for a runtime without the feature. `--keep ID` (repeatable) lets the game's own entry of that id stand for the fragment's one, at its place: fewer picture shapes, other defaults. `--check` changes nothing and exits 1 naming each manifest that is out of date.

`tools/manifest-check.sh [--bindings FRAGMENT | --fragment FRAGMENT | --keep ID | --skip ID]... MANIFEST.json...` runs `--check` with `packaging/settings-manifest.json` and the given fragments (a manifest that does not use the shared fragment, like the emulation players', calls `sync-manifest.py --fragment packaging/emulation-manifest.json [--skip ID]... --check` directly) (CI of a game: `manifest-check.sh --bindings packaging/bindings-gamecube.json packaging/recomplauncher.json`).

## Conventions the overlay itself reads

Beyond showing and editing rows, the overlay reads four keys, by convention, so a game that wants them keeps these names. All are read with `Instance::raw`, which falls back to the manifest's default.

- `main` config, `video/stats`: `"fps"` shows the frame rate over the game (`Overlay::draw(..., game_fps)`), `"detailed"` adds the frame time, a graph of the last frames, the lowest frame rates and the program's own figures (`Host::stats()`); anything else (`"off"`) hides it.
- `main` config, `overlay/key`: the keys that open and close the panel, from a bindings action whose `key` is `overlay/key` (F1 when the game has none); the overlay shows the first one in its hints. `overlay/pad` is the same for the pad and is read by the program, not by the overlay.
- `main` config, `overlay/language`: `"en"` (default) or `"fr"`, the language of the overlay's own texts and of the `l10n` entries.
- `main` config, `overlay/scale`: 0.75 to 1.5 (default 1), multiplies the size of the panel and of the statistics.
- `input` config, `glyphs`: which controller's button names the overlay shows (`GameCube`, `Xbox`, `Nintendo`, `PlayStation`).

## Tests

`tests/` (`overlay_core_tests`): parsing and every rejection rule (`page` and `l10n` included), the choice styles, reading each control from TOML and JSON (defaults, missing keys), writes (several keys per choice, slider rounding and clamping, bindings with `names`, separator and `max`, text with quotes, dynamic), comments and unknown keys kept, refused writes leaving the file untouched, `when`, `reload()` after an external edit, the shipped fragments and the sync tool on `tests/fixtures/` (`controls.json`: every control; `unsynced.json` / `synced.json`: a game manifest before and after the fragments are merged).
