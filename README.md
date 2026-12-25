# That Aliens Dark Descent Mod

An in-game mod menu for Aliens: Dark Descent on PC. It works with keyboard and mouse or a controller, and nothing changes in the game until you turn a row on.

The menu runs on [xtkit](https://github.com/XeTrinityz/xtkit), the kit my mods share.

## What it does

The menu has a page for each part of the game.

- Squad: health, stress, stealth, speed, weapons and supplies.
- Marines: your roster, with promotions, healing and rerolls, and a list of every perk, weapon, class, trait and piece of gear to give or take.
- Mission: the hive's aggressiveness and attacks, enemies, time, objectives, and markers for what's around you.
- Travel: teleport the squad to anything the markers can find, or to a spot you marked.
- Otago: materials, samples, supplies, staff, deployments, the Death Clock, infestation and research.
- Tools: save anywhere and load it back, camera zoom, field of view and the HUD.
- Settings: layout, menu size and side, opacity, the open key and the controller options.

Most rows are switches and sliders, and putting one back puts the game back. Rows that are on stay on through loads and game restarts. Others are one-off actions, and what those do stays in your save. Anything that changes your roster, your supplies on the Otago or the campaign for good asks first.

Rows that can't work right now, like most rows in the main menu, show a lock and the reason.

## Requirements

- Aliens: Dark Descent on Steam, build 21779086. Other stores haven't been tested.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) x64. It comes in the zip as `winmm.dll`.
- DirectX 12.

## Install

1. Open the game folder. In Steam, right-click Aliens: Dark Descent, then Manage, then Browse local files.
2. Copy the `ASF` folder from the zip into it and let it merge. You end up with `winmm.dll` next to `AliensDarkDescentGameSteam-Win64-Shipping.exe` in `ASF\Binaries\Win64`, and `plugins\ThatAliensDarkDescentMod.asi` beside it.
3. Start the game.

If another mod already gave you an ASI loader as `winmm.dll`, `version.dll` or `dinput8.dll`, keep yours and copy only the `plugins` folder.

When you update, copy the new files over the old ones. Your settings stay.

## Controls

The menu has two layouts. Keyboard and mouse gets a window you click around in. A controller gets a sheet at the side of the screen. It follows whatever you used last, and Settings can pin one.

| Action | Keyboard | Controller |
|---|---|---|
| Open or close | F1 | Both sticks pressed in |
| Look around, or go back to the menu | Middle mouse | |
| Move | Arrow keys | D-pad |
| Change a value | Left, Right | D-pad left, right |
| Select or toggle | Enter | A |
| Back | Backspace | B |
| Previous or next tab | Page Up, Page Down | LB, RB |
| Reset a row | Delete | Y |
| A row's options | Space | X |

Both layouts take these keys. While the keyboard and mouse layout has the mouse, Delete and Space stay with the menu and don't reach the game.

The game keeps running while the menu is open. You can change the open key in Settings, and turn off opening with the sticks there too. The welcome screen lets you pick another key for looking around.

### Hotkeys

With keyboard and mouse, point at a switch, slider, choice or button, press B and then the key you want, like F2 or Shift + F2. You can also click the small keycap after its name. Backspace takes it off again. The key works with the menu open or closed, and a message says what it did. On a slider it goes between the normal value and yours.

## Settings and logs

Everything lives in `Win64\plugins\ThatAliensDarkDescentMod`.

- `settings.toml` holds your settings and hotkeys. Delete it to go back to defaults.
- `logs\ThatAliensDarkDescentMod.log` is this run. `logs\ThatAliensDarkDescentMod.prev.log` is the run before.

When the game starts, the mod asks GitHub if there's a newer version and tells you if there is. It never downloads anything. Turn it off with Check for Updates in Settings, on the About tab.

## Other mods

The mod changes no game files. A pak mod that changes the same value as a row can clash with it, so leave that row alone or take the pak out.

If a game update breaks something, the rows that need it stop working and the rest of the menu keeps going.

## Reporting a problem

Send `ThatAliensDarkDescentMod.log` from the run where it went wrong. If the game crashed or you restarted it, send `ThatAliensDarkDescentMod.prev.log` too.

## Known limits

- Saves made with Save Now only show in the mod's own list. The game's load menu doesn't list them, so load one from the mod and let the game save before you take the mod out.
- The Launch Mission button can show the old number of deployments until you change rooms.
- Aggressiveness, Infestation Level and Reveal Map stay in your save once it's written.
- The spots you mark last until you close the game.
- Most of the testing was on Dead Hills and the Otago early in a campaign. Later missions and New Game Plus haven't been tested.

## Uninstall

Delete `winmm.dll`, `plugins\ThatAliensDarkDescentMod.asi` and the `plugins\ThatAliensDarkDescentMod` folder from `ASF\Binaries\Win64`. Keep `winmm.dll` if another mod uses it.

## Building

You need Visual Studio 2022 or newer with the C++ desktop workload and its CMake tools. vcpkg comes with Visual Studio.

The mod builds on xtkit. Clone it into `external\xtkit`, or set `XTKIT_DIR` to a checkout you already have.

```
git clone https://github.com/XeTrinityz/xtkit.git external/xtkit
powershell -NoProfile -ExecutionPolicy Bypass -File dev/build.ps1 -Preset release
python external/xtkit/dev/pack.py
```

The zip is written to `dist`. `pack.py` needs `pefile` (`pip install pefile`).

## Credits

- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG, MIT
- [Dear ImGui](https://github.com/ocornut/imgui), MIT
- [MinHook](https://github.com/TsudaKageyu/minhook), BSD 2-Clause
- [toml++](https://github.com/marzer/tomlplusplus), MIT
- [JSON for Modern C++](https://github.com/nlohmann/json), MIT
- [FreeType](https://freetype.org), FreeType License
- [zlib](https://zlib.net), zlib License
- [Manrope](https://github.com/sharanda/manrope) and [Space Grotesk](https://github.com/floriankarsten/space-grotesk), SIL Open Font License
- [Dumper-7](https://github.com/Encryqed/Dumper-7) by Encryqed, which mapped out the game

Their licence texts ship in `plugins\ThatAliensDarkDescentMod\licenses`.

## License

All rights reserved. Free to download and use for yourself. Re-uploading, selling, modifying or reusing any of it needs
my permission. See `LICENSE`.
