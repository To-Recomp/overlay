# To-Recomp/overlay

The in-game settings overlay of every To-Recomp game, on every platform. A recomp runtime (GameCube, PS2, Switch, PS3, DS, PSP...) runs on the player's PC; this library draws one menu over its window (a navigation on the left, cards of settings on the right, designed in Penpot) and edits the game's configuration files.

**It carries no setting of its own.** What it shows and what it lets the player change comes from the game's `recomplauncher.json` (the `config` and `settings` parts: the [launcher's format](docs/MANIFEST.md)), the same list the launcher shows in its Settings screens. A game on any console says what can be configured by listing it there; the overlay reads the manifest, reads the files it points at, draws the pages and writes the changes back (in place: comments and unknown keys are kept). The program applies the files it understands (volume, window mode, bindings...) when the overlay tells it they changed. The pages only a running program can fill (speed, capture, memory card, quick saves, mods, cheats) are described by the program through the `Host`; the overlay is in English and French.

Not affiliated with or endorsed by Bandai Namco Entertainment or any game publisher or console maker. This project contains no game files.

## Pieces

| Library | What it does |
| --- | --- |
| `torecomp_overlay_core` (`src/core`) | Parses the manifest, resolves it against the configuration files (TOML edited in place, JSON), gives the current value of each setting and writes one change, with the launcher's rules. No window, no graphics. |
| `torecomp_overlay` (`src/ui`) | The Dear ImGui overlay (SDL3 window; OpenGL 3, or Vulkan 1.3 with `-DTOREC_OVERLAY_VULKAN=ON`, see `include/torecomp/overlay/vulkan.h`): the design's pages and components, console-style navigation, key and button rebinding, host-filled pages, statistics, English and French. |

The program implements `torecomp::overlay::Host` (`include/torecomp/overlay/host.h`): the lists the manifest cannot know (audio devices, gamepads), key capture for rebinding, "suspend the game's input while the overlay is open", "the files changed", the rows of the pages only it can fill, restart and quit. See `docs/MANIFEST.md` for the format and its extensions, `docs/UI.md` for the overlay.

## Build and test

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

`tools/overlay_preview` opens a window with a flat picture and the overlay over it, for any manifest: `overlay_preview --manifest recomplauncher.json --data DIR --open` (`--demo` adds sample rows on every host page).
