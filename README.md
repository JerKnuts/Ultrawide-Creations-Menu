# Creation Menu Overhaul 0.6.11

Creation Menu Overhaul, formerly Ultrawide Creations Menu, gives Starfield's
Creations storefront a compact layout for standard and ultrawide displays.

## Features

- Applies the selected layout on the first Creations entry.
- Centers the Home banner above the Creation rows.
- Aligns banner arrows, tags, and slide indicators.
- Uses compact Home cards with more room for long titles and prices.
- Shows six larger Creation cards plus View All in each Home row in both modes.
- Keeps loading artwork and spinners inside their image slots.
- Displays full-width discount ribbons and localized Bundle labels.
- Uses a centered seven-column grid, spaced like Home, for View All and search results.
- Reworks the detail page and fullscreen gallery for both layouts.
- Gives the Options dialog enough height for every row.
- Fits up to ten compact Load Order entries above the command footer.
- Keeps the Like icon clear of the file size and version in Load Order.
- Uses the left checkbox for mouse enable and disable actions in Load Order.
- Keeps the installed-item actions, storage bar, and animated download progress aligned.
- Uses a narrower, centered Load Order Archive dialog.

## Requirements

- Starfield 1.16.244
- A matching version of SFSE
- [Native Ultrawide Menus 6.0](https://www.nexusmods.com/starfield/mods/9410)
  for Ultrawide only

Disable other mods that patch the Creations storefront layout before testing.

## Installation with Mod Organizer 2

1. Disable earlier Ultrawide Creations Menu or Creation Menu Overhaul installs.
   The renamed DLL can otherwise load alongside the old one.
2. Install the ZIP and choose a layout in the installer. Choose **Standard
   (16:9)** for displays such as 1920×1080, 2560×1440, and 3840×2160. Choose
   **Ultrawide (21:9)** for displays such as 3440×1440 and enable Native
   Ultrawide Menus.
3. Launch Starfield through SFSE. To switch layouts, reinstall the ZIP, choose
   the other layout, and restart the game.

The installer adds the DLL and the settings file for the chosen layout:

```text
SFSE/Plugins/CreationMenuOverhaul.dll
SFSE/Plugins/CreationMenuOverhaul.ini
```

## Compatibility and testing

Version 0.6.11 targets Starfield 1.16.244. Test the Standard option at 16:9 with
Native Ultrawide Menus disabled and the Ultrawide option at 3440×1440 with
Native Ultrawide Menus enabled. Full-width 32:9 is unverified.
Because the plugin patches runtime-specific native code, it should not be used
after a Starfield update until compatibility has been confirmed.

For a clean test, disable other Creations layout mods. Report the selected mode,
Starfield resolution, game version, and SFSE version. Attach
`Documents/My Games/Starfield/SFSE/Logs/Creation Menu Overhaul.log` when
describing a problem. If that log is missing, check `sfse.txt` in the same
folder: SFSE does not load the plugin on an unsupported game version.

## Build

Building requires XMake 3.0 or newer, Visual Studio 2022, and the CommonLibSF
submodule.

```powershell
git submodule update --init --recursive
xmake build CreationMenuOverhaul
.\staging\New-TestPackage.ps1
```

The packaging script checks the DLL's embedded version and creates one MO2-ready
FOMOD ZIP with its SHA-256 checksum under `build/staging/`.

After a Starfield update, check every patch site against the new executable
before launching the game:

```powershell
xmake build PatchCheck
.\build\windows\x64\release\PatchCheck.exe "<Starfield folder>\Starfield.exe"
```

The tool maps the executable read-only and runs each layout group's stock-byte
checks for both modes. It exits with code 1 if any site differs.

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
