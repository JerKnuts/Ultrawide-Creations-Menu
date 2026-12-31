# Creation Menu Overhaul architecture

The ZIP holds the SFSE DLL, an INI with `Mode=Auto`, and the license files.
Both layouts apply compact widget geometry. Standard uses the stock 16:9
viewport. Ultrawide requires Native Ultrawide Menus for the engine viewport and
cursor bounds. In that mode the plugin bypasses the Marketplace startup and
resize aspect caps so the native storefront can use the supplied viewport.

On the first Creations entry, Auto and Ultrawide select the Ultrawide layout
only when Native Ultrawide Menus is loaded and the viewport aspect is at least
2.2. Otherwise the Standard layout is used.

The storefront constructor hook reads the Creations movie viewport before
the splash and Home widgets are created. Layout uses the movie aspect unless
the visible game window is narrower. Both sizes are recorded in the log.

`src/GameLookup.h` finds the game code at startup. Each function the plugin
patches or calls is matched by its length and every byte outside its address
fields; data addresses are read from the matched code. Every function must match
exactly once, or nothing is patched. On the tested version a failed lookup, for
example because another plugin changed a function first, falls back to the
known addresses. `tools/generate_signatures.py` writes `src/GameSignatures.h`.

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

The storefront scales by width on a wide screen, so Ultrawide sizes cards, row
pitch, and the Home banner by `(16/9) / aspect` to match Standard on screen, and
fits more tiles across. `CardMetrics` holds the result. Cards and the banner are
positioned by their centers. The page header and footer are still drawn at the
engine's size.

Ultrawide also halves the category headings and View All label, tightens the
category list, moves the row arrows inward, and grows the banner downward,
because the page fades out anything above the banner's stock top edge. The
banner row and its arrows take clicks over the banner's own height; the stock
900 px area would cover the first card row.

The entry notice is skipped by jumping past its drawing and waiting to the step
that closes it. That step is what shows Home, so it still runs.

Native Ultrawide Menus is a separate download for the Ultrawide layout.
