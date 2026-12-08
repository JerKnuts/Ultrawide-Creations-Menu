# Changelog

All notable changes to Creation Menu Overhaul, formerly Ultrawide Creations Menu, are documented here.

## [Unreleased]

- Licensed the project under GPL-3.0 with the Modding and Linking Exceptions,
  matching CommonLibSF.

## [0.6.11] - 2026-12-07

- Moved the storage space bar below the detail page buttons in Standard.

## [0.6.10] - 2026-12-07

- Restored the missing right arrow on the detail page preview in both modes, and
  moved Standard's left arrow out toward the edge of the image.
- Made Standard's description text 25% larger.
- Replaced the separate Standard and Ultrawide ZIPs with one FOMOD installer
  that asks for the layout.

## [0.6.9] - 2026-12-07

- Stopped cards on View All and search results, including View More by Author,
  from cutting each other off. They now use the same spacing as Home, in seven
  columns instead of eight.

## [0.6.8] - 2026-12-06

- Applied each layout feature's patches all together or not at all, so a
  conflicting mod can no longer leave a layout half applied.
- Kept the Load Order checkbox clickable when the storefront is pillarboxed,
  such as Standard on an ultrawide display.
- Logged a warning if the plugin runs on an unsupported game version, and
  documented that SFSE records its own refusal in `sfse.txt`.
- Positioned both fullscreen gallery arrows together, and corrected the
  trampoline space check for their hooks.
- Added the PatchCheck tool, which checks every patch site against a
  `Starfield.exe` without launching the game.

## [0.6.7] - 2026-11-26

- Shortened Ultrawide Home cards to give category headings clearance from the row above.

## [0.6.6] - 2026-11-26

- Brought Standard's six larger Creation cards plus View All to Ultrawide Home.
- Adjusted Ultrawide artwork height and heading clearance for the shorter viewport.

## [0.6.5] - 2026-11-26

- Sized the Standard disclaimer panel to the text bounds with a small horizontal margin.

## [0.6.4] - 2026-11-26

- Enlarged the disclaimer panel and text by about 34% in Standard mode.
- Added space below Standard Home headings so the cards no longer overlap the category titles.

## [0.6.3] - 2026-11-26

- Restored the partially visible next row on Standard Home so it can show through the stock footer fade.

## [0.6.2] - 2026-11-26

- Enlarged Standard Home cards and arranged them in two rows, each with six Creation cards and a separate View All tile.

## [0.6.1] - 2026-11-26

- Packaged Standard and Ultrawide as separate downloads.
- Brought the compact detail actions, gallery, storage bar, and download progress layout to Standard.

## [0.6.0] - 2026-11-26

- Renamed the mod to Creation Menu Overhaul.
- Added a FOMOD with Standard (16:9) and Ultrawide (21:9) options.
- Added a standalone Standard layout that uses Starfield's stock viewport and brings the compact Home, results, and Load Order layouts to 16:9.
- Retained Native Ultrawide Menus integration for the Ultrawide option.

## [0.5.17] - 2026-11-26

- Applied the compact layout before the warning splash and Home widgets are constructed.
- Removed the storefront's startup aspect cap to match its resize behavior.
- Logged the Creations movie and game window sizes separately to diagnose pillarboxing.

## [0.5.16] - 2026-11-26

- Waited for the game window before choosing the Creations layout dimensions.
- Used a six-row Load Order layout when ten compact rows would not fit.

## [0.5.15] - 2026-11-20

- Kept the Like icon clear of file size and version in Load Order.
- Limited mouse enable and disable actions in Load Order to the left checkbox.
  Clicking the row still selects it for keyboard reordering with `X`.

## [0.5.14] - 2026-11-16

- Reduced the Load Order Archive dialog from 1600 to 1400 logical pixels wide.
- Recentered the dialog frame, header, title, and both archive actions.

## [0.5.13] - 2026-11-16

- Constrained the animated download-progress fill to the compact Download
  button width.
- Prevented download progress from drawing behind neighboring detail actions.

## [0.5.12] - 2026-11-16

- Reduced the Load Order Archive dialog from 2000 to 1600 logical pixels wide.
- Recentered the frame, header, title, and both actions at the smaller size.

## [0.5.11] - 2026-11-16

- Reduced and recentered the Load Order Archive dialog width.
- Kept the title, background, and both archive actions aligned with the smaller
  window.

## [0.5.10] - 2026-11-16

- Shortened the detail page's storage-capacity bar from the left.
- Prevented the capacity bar and labels from overlapping the five-button action
  row shown for installed Creations.

## [0.5.9] - 2026-11-16

- Added a compact ten-row layout to the Load Order menu.
- Capped the Load Order list above the command footer so the final entries no
  longer run off the bottom of the ultrawide viewport.
- Kept row geometry, text, selection, scrolling, and scrollbar limits in sync.

## [0.5.8] - 2026-11-15

- Finalized the standalone project documentation and release structure.
- Simplified dependency handling to require only Native Ultrawide Menus.

## [0.5.7] - 2026-11-15

- Fixed the fullscreen gallery arrows overlapping at the image center.
- Positioned both arrows from absolute image-edge coordinates.

## [0.5.6] - 2026-11-15

- Added fullscreen gallery arrow positioning helpers.
- Centered the arrows vertically on the resized artwork and moved them beyond
  its left and right edges. This release still allowed both arrows to inherit
  the same horizontal position and was superseded by 0.5.7.

## [0.5.5] - 2026-11-15

- Raised height-constrained fullscreen artwork into the visible center.
- Retained the gallery's stock vertical anchor and moved its arrows upward.

## [0.5.4] - 2026-11-15

- Constrained fullscreen gallery artwork by the available ultrawide height.
- Preserved the artwork's 16:9 aspect ratio and recentered it horizontally.

## [0.5.3] - 2026-11-15

- Installed the Creations layout during SFSE post-load, before the first-entry
  disclaimer is constructed.
- Added a desktop-size startup fallback when the Starfield scene and window are
  not yet available.

## [0.5.2] - 2026-11-15

- Added a live Starfield window-size fallback for first-entry initialization.
  The first disclaimer still initialized before the covered menu callbacks, so
  this release was superseded by 0.5.3.

## [0.5.1] - 2026-11-15

- Renamed the MO2 archive so Quick Install defaults to Ultrawide Creations Menu.

## [0.5.0] - 2026-11-15

- Created Ultrawide Creations Menu as a standalone SFSE plugin.
- Collected the Creations storefront layout and stability changes into a
  standalone plugin.
- Integrated with Native Ultrawide Menus 6.0 for the shared viewport and cursor.
- Removed the Creations-only 16:9 viewport cap without changing the game's
  shared aspect constant.
- Added compact Home cards and banners, eight-column result grids, corrected
  discounts and Bundle badges, loading-artwork guards, dialog fixes, compact
  detail pages, and horizontal detail actions.
