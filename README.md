# Creation Menu Overhaul 1.0.0

Creation Menu Overhaul, formerly Ultrawide Creations Menu, gives Starfield's
Creations storefront a compact layout for standard and ultrawide displays.

**Tested with Starfield 1.16.244 (Steam).** After a game update the mod looks for
the Creations menu code again. If that code only moved, the mod keeps working.
If it changed, the menu stays stock until a new version of the mod is released.

## Features

- Picks the Standard or Ultrawide layout to suit your screen.
- Skips the notice shown on entering Creations.
- Keeps working after game updates that only move the menu code.
- Centers the Home banner above the Creation rows.
- Aligns banner arrows, tags, and slide indicators.
- Uses compact Home cards with more room for long titles and prices.
- Draws cards at the same size and shape on 16:9 and 21:9 screens of the same
  height. A Home row holds six Creations plus View All on 16:9, and eight plus
  View All on 21:9.
- On 21:9, shrinks the category headings and category list, and brings the row
  arrows in from the screen edges.
- Keeps loading artwork and spinners inside their image slots.
- Displays full-width discount ribbons and localized Bundle labels.
- Uses a centered grid, spaced like Home, for View All and search results:
  seven columns on 16:9 and nine on 21:9.
- Reworks the detail page and fullscreen gallery for both layouts.
- Gives the Options dialog enough height for every row.
- Fits up to ten compact Load Order entries above the command footer.
- Keeps the Like icon clear of the file size and version in Load Order.
- Uses the left checkbox for mouse enable and disable actions in Load Order.
- Keeps the installed-item actions, storage bar, and animated download progress aligned.
- Uses a narrower, centered Load Order Archive dialog.

## Requirements

- Starfield 1.16.244 on Steam
- [SFSE](https://sfse.silverlock.org/) for that game version
- For the Ultrawide layout only:
  [Native Ultrawide Menus 6.0](https://www.nexusmods.com/starfield/mods/9410)

## Installation

1. If you used Ultrawide Creations Menu or an earlier Creation Menu Overhaul,
   remove or disable it. The old DLL has a different name and would load too.
2. Install the ZIP with your mod manager, such as Mod Organizer 2. There are no
   choices to make.
3. On a 21:9 display, also install and enable Native Ultrawide Menus.
4. Start Starfield through SFSE.

The ZIP contains:

```text
SFSE/Plugins/CreationMenuOverhaul.dll
SFSE/Plugins/CreationMenuOverhaul.ini
Docs/Creation Menu Overhaul/    (license and source information)
```

## Layouts

| Your setup | Layout used |
| --- | --- |
| 16:9 display | Standard |
| 21:9 display with Native Ultrawide Menus | Ultrawide |
| 21:9 display without Native Ultrawide Menus | Standard, with bars at the sides |

To choose yourself, set `Mode` in `CreationMenuOverhaul.ini` to `Standard` or
`Ultrawide`, then restart the game. The default is `Auto`. `Ultrawide` still
falls back to Standard when Native Ultrawide Menus is missing or the screen is
not wide enough.

The layout is set the first time you open Creations. Restart the game after
changing your resolution. 32:9 and 16:10 displays are untested.

## Troubleshooting

- **The menu looks unchanged.** Check that you started the game through SFSE.
  After a game update, `Creation Menu Overhaul.log` says if the menu code could
  not be found. SFSE records a plugin it would not load in `sfse.txt`.
- **Parts of the menu look broken or unchanged.** Disable other mods that change
  the Creations menu layout.
- **Reporting a problem.** Include your screen resolution, game version, SFSE
  version, and `Creation Menu Overhaul.log`. The logs are in
  `Documents/My Games/Starfield/SFSE/Logs/`.

## Build

Building requires XMake 3.0 or newer, Visual Studio 2022, and the CommonLibSF
submodule.

```powershell
git submodule update --init --recursive
xmake build CreationMenuOverhaul
.\staging\New-TestPackage.ps1
```

The packaging script checks the DLL's embedded version and creates one
mod-manager ZIP with its SHA-256 checksum under `build/staging/`.

After a Starfield update, check the new executable before launching the game:

```powershell
xmake build PatchCheck
.\build\windows\x64\release\PatchCheck.exe "<Starfield folder>\Starfield.exe"
```

The tool finds the menu code the way the plugin does and runs each layout
group's stock-byte checks for both modes. It repeats them with the code moved,
and confirms that changed code is rejected. It exits with code 1 on any failure.

The source names game code by its address in the tested version. After using a
new address, regenerate the fingerprints from that version's executable (needs
Python with numpy):

```powershell
python tools/generate_signatures.py "<Starfield folder>\Starfield.exe"
```

## Releases

See [CHANGELOG.md](CHANGELOG.md) for the release history.

## License

Copyright (C) 2026 JerKnuts

Creation Menu Overhaul is licensed under the GNU General Public License version
3 ([COPYING](COPYING)), with the Modding Exception and Linking Exception in
[EXCEPTIONS](EXCEPTIONS).

It is built with [CommonLibSF](https://github.com/Starfield-Reverse-Engineering/CommonLibSF)
and commonlib-shared, under the same terms, and
[spdlog](https://github.com/gabime/spdlog), under the MIT License.
