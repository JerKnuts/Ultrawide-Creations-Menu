# Creation Menu Overhaul architecture

The ZIP is a FOMOD installer. It adds the SFSE DLL and the INI for the chosen
layout, Standard or Ultrawide.
Both modes apply compact widget geometry. Standard uses the stock 16:9 viewport.
Ultrawide requires Native Ultrawide Menus for the engine viewport and cursor
bounds. In that mode the plugin bypasses the Marketplace startup and resize
aspect caps so the native storefront can use the supplied viewport.

The storefront constructor hook reads the Creations movie viewport before
the splash and Home widgets are created. Layout uses the movie aspect unless
the visible game window is narrower. Both sizes are recorded in the log.

Storefront-specific patches adjust Home, View All, search, details, Load Order,
and Options. Each feature's patches form one group: every site's stock bytes
are checked before any of them is written, so a mismatch skips the whole
feature rather than leaving its layout, input, and scrolling out of step.
`tools/PatchCheck.cpp` runs the same groups against a mapped `Starfield.exe`.

The Load Order pass derives a footer-safe list bottom from the
logical viewport and changes its row geometry and scroll window together. Its
archive popup uses a separate centered compact rectangle set. Mouse clicks on
a row toggle its entry only over the left checkbox. The hit test maps the
cursor through the storefront's centered movie area, so it stays aligned when
the window is wider than the layout.
All geometry uses the aspect selected on the first Creations entry in the
session. Changing resolution afterward requires a restart.
The artwork draw guard checks the current cache entry before drawing
a tile. Standard places the storage-capacity widget under the detail action row.
Ultrawide has no room there, so it begins after the full installed-item row.

The ordinary detail preview is wider than the gallery widget that positions its
arrows. The plugin places both arrows from the preview rectangle and removes the
gallery clip from them.

The fullscreen detail gallery uses a centered 16:9 rectangle derived from
the logical viewport height. Its horizontal half-size and arrow offsets are
updated with the rectangle. The vertical position retains the stock anchor
because the gallery widget continues to expose a 2160-high coordinate space.
Fullscreen arrow calls are redirected through two narrow position helpers so
their centers follow the resized image rather than the old gallery midpoint.

Native Ultrawide Menus is a separate download for the Ultrawide layout.
