# Changelog

All notable changes to Creation Menu Overhaul, formerly Ultrawide Creations Menu, are documented here.

## [Unreleased]

## [1.0.0] - 2026-12-30

First full release. The same plugin as 0.9.4 with the documentation brought up
to date. Since 0.6.11:

- One plain ZIP that picks the Standard or Ultrawide layout automatically.
- Ultrawide Home, View All and search match Standard's card size and show more
  cards.
- Survives game updates that only move the menu code.
- Skips the notice shown on entering Creations.
- Licensed under GPL-3.0 with the Modding and Linking Exceptions.

## [0.9.4] - 2026-12-30

- The notice shown on entering Creations is now skipped without being drawn.

## [0.9.3] - 2026-12-30

- Experimental: the entry notice now closes at once, without waiting for the
  store to load.

## [0.9.2] - 2026-12-30

- Moved the Ultrawide Home row arrows inward and centered them on their rows.

## [0.9.1] - 2026-12-30

- Made the Ultrawide category list more compact.
- The notice shown on entering Creations now closes once the store has loaded,
  without the eight-second minimum.

## [0.9.0] - 2026-12-30

- The plugin now finds the Creations menu code by fingerprint instead of
  refusing to load on other game versions. It keeps working if an update only
  moves that code, and leaves the menu stock if the code changed.

## [0.8.4] - 2026-12-30

- Grew the Ultrawide banner downward instead of upward, clear of the header fade,
  which also keeps the tags and slide dots on it.
- Tightened the Ultrawide Home row spacing to make room.

## [0.8.3] - 2026-12-30

- Made the Ultrawide banner taller, growing upward, and centered its arrows on it.
- Lowered the Ultrawide slide dots into line with the tags.

## [0.8.2] - 2026-12-30

- Fixed the banner and its arrows taking clicks far below the banner, which
  blocked the first Home row.

## [0.8.1] - 2026-12-30

- Shrunk the Ultrawide banner tags and slide dots to match the smaller banner.
- Halved the Ultrawide category headings and View All label, and moved the Home
  cards up under the smaller headings.

## [0.8.0] - 2026-12-30

- Made Ultrawide Home, View All, and search look like Standard does on the same
  monitor: cards have the same size and shape, rows have the same spacing, and
  the banner shrinks to match. A Home row now holds eight Creations plus View
  All, results use nine columns, and a third Home row is visible.

## [0.7.0] - 2026-12-30

- The layout is now chosen automatically: Ultrawide on a wide screen with Native
  Ultrawide Menus, and Standard otherwise. `Mode=Standard` and `Mode=Ultrawide`
  in the settings file still choose it by hand.
- Ultrawide without Native Ultrawide Menus, or on a screen that is not wide
  enough, now uses the Standard layout instead of leaving the menu unchanged.
- Replaced the installer's layout choice with a plain ZIP.
- Licensed the project under GPL-3.0 with the Modding and Linking Exceptions,
  matching CommonLibSF, and added the license files, third-party notices, and
  source link to the ZIP.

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
