# superfar

Dual-pane GUI file manager for Linux. Directory Opus workflow (tree, dual
pane, tabs, preview, multi-rename, folder sync), Thunar weight, FAR-style
function keys. Keyboard first, one window, follows the OS theme.

## Philosophy

Simplicity and readability over cleverness. Less is more. Every feature must
justify its complexity cost. Prefer well-tested platform libraries over new
abstractions. The bar is Thunar: match its time to first rows, stay lean,
beat it on keyboard workflow. Never get in the way: no popups, no
toolkit-imposed layout, no colours of its own.

## Why it exists (Thunar pain points)

These are the product. When in doubt, they win.

1. **Dual pane is the default.** Two panes always open; Ctrl+F1 / Ctrl+F2
   hide the left / right pane.
2. **Tabs per pane.** A tab owns its folder, sort, filter, selection,
   cursor and trail (back, forward). Tabs are restored on start.
3. **The active pane is unmistakable.** Each pane has its own path bar,
   tab strip (at the bottom, Opus style) and status line. The active pane
   gets an accent border and highlighted path bar; the inactive pane shows
   its cursor as an outline only. Never one shared path bar.
4. **Folder tree on the left.** One tree for the window that follows the
   active tab of the active pane. Selecting a folder navigates that tab.
5. **Function key bar, not menus.** A clickable bar at the bottom shows
   F1 to F10 with their actions; a held Shift, Ctrl, Alt, Ctrl+Shift or Alt+Shift relabels it.
   The menu bar is hidden; F9 shows it; a right click has a short menu.
6. **Folder counts and sizes.** Folders show their item count by default on
   local filesystems. An opt-in mode (per tab, toggled from the function
   bar) computes recursive size and count down the tree, Opus style. F3 on
   a folder computes its size.
7. **One window, no popups.** Progress, conflicts, confirmations, password
   prompts, open-with and errors appear inside the window. Copy progress
   is Opus grade: a one-line job strip that expands into a panel with
   from / to, current item bar, overall bar (items and bytes), elapsed and
   remaining, a throughput graph, and Skip, Pause, Unattended and Abort.
   Unattended never stops: it applies the default policy, logs every skip
   and failure, and shows the list when the job ends.
8. **Columns fit their content.** Size, count and date never truncate; each
   pane keeps its own set, order and widths, changed from its header.
9. **Previews are big.** Ctrl+F4 previews the cursor item. By default it
   borrows the opposite pane (the window is often one column wide in a
   scrolling layout); a config option gives it a dedicated third slot, Opus
   style. Same component, same key, different slot. Images fit the slot,
   text shows its head, a PDF its pages, a video plays, audio shows its tags
   and plays on Ctrl+P only, folders show count and recursive size, archives
   a summary (counts, sizes, one folder or a tarbomb, newest member, dropped
   paths) and the top of their tree, anything else type, size, dates, mode.
10. **It follows the OS theme.** The app never defines a colour. Whatever
    the platform theme says (Kvantum, qt6ct, Fusion) is what it looks like.

## Stack

- C++23, CMake + Ninja, warnings as errors with `-DSUPERFAR_WERROR=ON` (dev, CI)
- Qt 6 Widgets only: Core, Gui, Widgets, DBus. No QML, no KDE Frameworks
- GIO (GLib) for the filesystem: local and remote (GVfs), trash, mounts,
  monitors, MIME, default apps, copy and move. GLib is not GTK (Thunar too)

Rationale: Qt Widgets keeps current index and selection apart (a FAR
cursor needs that), virtualizes 100k rows, takes the platform theme and
server-side decorations, and paints on the CPU. GIO is the only complete
Linux VFS outside KDE, and its async callbacks land on the Qt main thread
(Qt's dispatcher runs the GLib main loop).

Rejected: GTK4 + Rust (GPU renderer memory, client-side decorations, a
selection model that fights a FAR cursor), Rust-native toolkits, KDE
Frameworks, GTK3, QML, web / Flutter / wx, a separate backend process.

## Dependencies

Allowlist: Qt6 (Core, Gui, Widgets, DBus, Test), GLib / GIO, libglycin
(sandboxed image decoding for the preview; if unpackaged, decode in a
child process of our own binary, never in-process). Config is QSettings
INI; no TOML library. Anything else needs a one-line justification in the
commit that adds it. Never: QML, KDE Frameworks, GTK, WebEngine,
GStreamer, Poppler, Boost, an auto-updater, a search indexer.

## Keys (FAR-style, remappable)

- Each command has a function key where one fits (the bar shows it), chords
  second. Shift: the plain key in another form (F9, F10: undo, redo). Ctrl: what
  is shown, F1 to F4 the window, F5 to F10 the tab. Alt: tools, panels, then marks;
  never Alt+F4. Ctrl+Shift: the overflow, F1 / F2 back, forward (Alt+Left / Right); then Alt+Shift
- Tab switches panes; Shift+Tab the tree; Ctrl+Shift+F3 (Ctrl+U) swaps the panes'
  folders, Ctrl+Shift+F4 brings the other here; Ctrl+T new tab, Ctrl+W close, Ctrl+Tab
  cycles, Ctrl+Shift+F9 / F10 or a drag move it, Ctrl+F10 (Ctrl+Shift+L) locks it ([name])
- F1 help (Shift+F1 about), F2 rename inline (Tab: the row's mode and
  owner cells, when shown), F3 view (/ finds, n next, : line, w wraps; a folder:
  compute size), F4 edit, F5 copy, F6 move, F7 mkdir (a; b/c), F8 trash, F9 menu, F10 quit
- Shift+F2 multi-rename panel for the marked items (wildcard, regex,
  find and replace, {n} numbering, case, presets)
- Shift+F5 folder sync panel: compares the active tab with the other
  pane's by size, time and optional SHA-256; copies or trashes the
  checked differences through the job engine
- Shift+F6 extracts the marked archives whole, one job each, into the other
  pane's folder or one typed (made if missing); on an archive's right-click menu
- Alt+F5 pack panel: the marked items into a new zip, tar.gz, tar.xz, tar.zst
  or 7z (name, level, this folder or the other pane's) by bsdtar in a child, like
  a copy; a zip or 7z under a password is 7z's, the password on its stdin
- Ctrl+F3 the tree; Ctrl+F5 recursive sizes and counts for the tab (Items
  shows the direct count otherwise); Ctrl+F6 thumbnails (tumbler over D-Bus,
  taller rows); Ctrl+F7 (Ctrl+H) hidden files; Ctrl+F8 the column list;
  Ctrl+F9 syntax colours (bat); a header click sorts, a drag moves it
- Shift+F4 new file, Shift+F7 links in the other pane, Shift+F8 delete for good, Alt+F7 find
  in tree (fuzzy name; size>1M, newer:7d, text:word; results in a tab); Ctrl+Z
  (Shift+F9) undoes, Ctrl+Shift+Z redoes; in the trash Ctrl+Shift+F7 restores, F8 empties
- Insert or Shift+Down selects and moves down, Shift+Up selects and moves
  up; Space selects when the filter is empty; Alt+F9 (Ctrl+=) / Alt+F10
  (Ctrl+-) select and deselect by glob; Ctrl+A all; Alt+F8 (*) inverts;
  Ctrl+Shift+A clears. Selection is marks, separate from the cursor; a
  folder's marks come back when the tab returns to it after a trip into
  a subfolder or an archive
- Enter opens with the default app; Shift+F3 (Shift+Enter) the open-with
  bar (filter, Ctrl+Enter sets the default, no match runs as a command);
  Alt+F2 (Alt+Enter) properties (mode and owner, down folders if asked); Esc
  clears the filter, closes the viewer or panel, then the preview, then marks
- Alt+F6 (Ctrl+D) bookmarks the current folder (or removes the bookmark)
- Type to quick-filter the current tab (fuzzy, prefix-biased). Backspace
  edits the filter while one is set and goes up otherwise; Esc clears it
- Backspace and Left go up; Right and Enter open the cursor folder, Shift+Right
  (Alt+Shift+F2) expands it in the list, Shift+Left (Alt+Shift+F1) collapses; Enter
  on an archive (zip, tar.*, 7z, rar, iso, ...) opens it as a read-only folder listed
  by bsdtar in a child, F5 extracts the marked members to the other pane. A password is
  asked in the window, kept for the stay, never stored, never in argv; 7z is optional
- Ctrl+L edits the path (accepts remote URIs and admin:///path, root by
  polkit; an unmounted one is mounted, credentials asked in the window);
  Alt+F1 (Ctrl+G) go to folder, fuzzy over history by frecency; Ctrl+R reloads
- Tree roots: filesystem, trash, GTK bookmarks, mounts and volumes.
  Choosing a volume mounts it; F8 on a mount in the tree unmounts it
- Ctrl+Space focuses the command line, which runs in the active tab's
  directory in a terminal (xdg-terminal-exec, else $TERMINAL, else a known
  one) and holds the window until Enter; Ctrl+Enter inserts the name; Alt+F3
  that terminal there; Ctrl+Shift+F5 (Ctrl+Shift+C) / F6 copy paths / names as text
- Ctrl+F4 (Ctrl+Q) preview (Ctrl+Home / PgUp / PgDown / End page a PDF or
  seek, Ctrl+P plays, Ctrl+M mutes video, Ctrl+0 zooms); Ctrl+C / X / V cross apps

## Config

`~/.config/superfar/superfar.ini` is the user's: written with defaults on
first run, then touched once per version, as text, only to add a new
command's line or move one still at an old default. `[keys]` has one line per command (`Copy=F5`,
`GoUp="Backspace;Left"`; empty unbinds). `[columns/left]` and
`[columns/right]` seed a pane with `order=` and `hidden=`. `[layout]` has
`split=side-by-side|stacked` and `preview=borrow|third`.
`~/.local/state/superfar/state.ini` holds what the app writes on its own:
`[session]` tabs per pane (hidden, locked, sizes, thumbs, sort, cursor),
active tab and pane, tree shown or not; `[history]` the Ctrl+G folders by
count and last visit; `[window]` size; `[layout]` splitter sizes;
`[columns/*]` widths and, once the window changes them, order and hidden.

## Layout

```
+--------+---------------------------+---------------------------+
|        | path bar (left)           | path bar (right)          |
|  tree  | list                      | list (or preview slot)    |
|        | tabs (left)               | tabs (right)              |
|        | status: items, selection  | status: items, free space |
+--------+---------------------------+---------------------------+
| job strip (only while a job runs; conflicts and confirms here)  |
| command line                                                    |
| 1 Help 2 Rename 3 View 4 Edit 5 Copy 6 Move 7 Mkdir 8 Trash ... |
+-----------------------------------------------------------------+
```

The optional third preview slot is right of both panes; one QSplitter.

## Architecture

Three CMake targets. `core` links QtCore and GIO only, never QtGui or
QtWidgets; the linker enforces the split. `app` is a static library (all but
main) over core and Widgets, linked by the program and by the window test.

```
src/core/             no widgets, GIO only, tested headless with QtTest
  listing.cpp         GIO enumerate in batches, generation id, cancellable
  entry.h             Entry: raw name, type, collation key and, from the
                      listing's stat, size, mtime, mode, uid, gid
  sort.cpp            natural sort by GLib collation key, dirs first
  unixattrs.cpp       mode and owner as text and back, id names cached
  dirsize.cpp         recursive size and count walker (see rule 9)
  jobs/               copy, move, link, trash, delete, restore, extract, pack,
                      attributes, undo: one worker thread each, progress, pause, skip,
                      cancel, conflict policy, error log. Copy and move are
                      g_file_copy and g_file_move with a progress callback:
                      Pause blocks in it, Skip cancels the per-file
                      cancellable. A failed trash offers permanent delete.
                      Extract and pack run bsdtar; attributes is chmod -R with
                      X. Each records what it did (undo.h); undo inverts it,
                      records the inverse (redo), trashes, asks before deleting
  monitor.cpp         coalesced: entries came or went, or one changed in place
  apps.cpp            GAppInfo: default app, open-with list, terminal apps
  mounts.cpp          volumes, mount, unmount; admin.cpp: admin:// past denials
  compare.cpp         folder sync engine: name, size, mtime, hash
  child.cpp           a program run for its output, killed on cancel
  archive.cpp         bsdtar's listing; sevenzip.cpp: 7z's, when encrypted
src/app/
  mainwindow*.cpp     tree, two panes, preview, keys; _jobs, _prompts, _session
  tree.cpp            QTreeView over a lazy model, folders only
  pane/pane.cpp       tab strip, active tab, path bar, status line
  pane/tab*.cpp       one folder view: location, filter, marks, find results, expander
  pane/listmodel*.cpp QAbstractTableModel over core's vector<Entry>
  pane/columns.cpp    the column table: name, label, width, default, sort
  pane/delegate.cpp   row painting: cursor outline, marks, palette roles
  funcbar.cpp         function key bar, modifier-aware labels
  menu.cpp            the F9 menus and the right-click menus, one table
  jobs/strip.cpp      job strip: running and queued rows, conflict, confirm bars
  jobs/panel.cpp      expanded job panel; throughput graph via QPainter
  viewer.cpp          F3 viewer, windowed reads; highlight.cpp: bat's colours
  preview.cpp         the preview, placed in whichever slot config says
  cmdline.cpp         command line
  keymap.cpp          FAR table, remappable from config
  config.cpp          QSettings INI: the config and the state file
```

### Rules

1. **Per-file work stays in the viewport.** Icon, content type and folder
   counts are queried when a row is painted, with a small cache. Size, date,
   mode and owner come with the listing: GIO's local enumerator stats each
   entry anyway, so sorting by them is free. Measure before adding one.
2. **The model is not a list of objects.** `listmodel.cpp` wraps a plain
   vector<Entry>. Sorting and filtering change the vector and emit one
   reset. No QObject, no QStandardItem per row.
3. **Cursor and selection survive everything.** After a reset the cursor is
   restored by name and scrolled into view; going up puts the cursor on the
   folder just left; marks are kept by name across monitor reloads.
4. **Stale work is harmless.** Every async request carries the tab's
   generation id; navigation bumps it and old replies are dropped.
   In-flight loads are cancelled with a GCancellable.
5. **Stream large folders.** The first batch paints before the load ends, and
   what is done to its rows (cursor, marks) stays. No extra trip to a thread
   before it: that ends behind the first paint (35 ms).
6. **Native paths.** Never assume UTF-8. Names are bytes from GIO;
   convert with the display-name function only for painting.
7. **No god classes.** A class past about 15 fields gets split. Files stay
   under about 600 lines. Pane and tab are separate for this reason.
8. **Untrusted content is not decoded in-process.** Images go through
   libglycin or a child process. The preview reads text as plain bytes,
   capped at 1 MiB. The F3 viewer has no cap: it reads windows through a
   seekable stream. Nothing is parsed. Thumbnails use the freedesktop
   cache and tumbler over D-Bus. No other decoders in the process.
9. **Recursive sizes are opt-in background work.** One worker pool, visible
   rows first, results cached by (device, inode, mtime), cancelled on
   navigation. Local filesystems only by default. Never follow symlinks,
   never cross mount points, count hard links once per walk. Cells show
   partial totals while the walk runs. Item counts follow the same local
   only rule and are invalidated by monitor events.
10. **One toplevel window.** Anything that would be a dialog is an
    in-window bar or overlay, including mount passwords and open-with.
11. **No colour literals.** Painting uses palette roles from the style
    option; stylesheets, if any, set spacing only; syntax colours are bat's.
    The acceptance test is switching the system theme while the app runs.
12. **Columns are sized from font metrics.** Size, count and date get a
    fixed width from their widest string; Name takes the rest, down to a floor,
    then the list scrolls. Never resize-to-contents on a virtualized view.
13. **Inactive tabs do nothing.** A change seen by an inactive tab's
    monitor only marks it dirty; walks are cancelled; a dirty tab reloads
    when it becomes current.
14. **Tree and pane never ping-pong.** Programmatic selection in either
    direction sets a guard; only user actions navigate.
15. **Symlinks.** Enter follows; copy and move copy the link, not the
    target; the list shows the target; attribute jobs never follow.
16. **Lean by construction.** Bounded bytes per entry, no process for
    thumbnails or indexing, nothing runs while no pane is visible.

## Performance budget

`tools/bench.sh` opens a 100,000-entry folder and a 2,000-entry folder in
superfar and Thunar, warm cache by default and cold with `--cold`. It
reports time to first frame (window mapped, seen by hyprctl), superfar's own
marks (first rows, loaded), and memory once settled: PSS and anonymous
memory. PSS drifts with whatever else maps Qt, so gates are on anonymous
memory. Thunar is shown for reference, never a gate.

Gates, warm cache; measured on v0.8.2, 2026-11-06, on a quiet machine:

| measure                            | gate     | measured |
|------------------------------------|----------|----------|
| first frame, empty window          | < 80 ms  | 30 ms    |
| first rows, 100k folder            | < 100 ms | 70 ms    |
| loaded, 100k folder                | < 1 s    | 0.55 s   |
| anonymous memory, empty window     | < 8 MB   | 5.0 MB   |
| anonymous memory, 2k folder open   | < 16 MB  | 9.5 MB   |
| anonymous memory, 100k folder open | < 60 MB  | 46 MB    |
| anonymous memory after leaving it  | < 24 MB  | 14 MB    |

The 100k folder costs about 370 bytes per entry today (name, display string,
collation key, row index, name hash, mode, ids). That is the number to shrink,
not the gate to loosen. A milestone is not done while it misses a gate.

## Milestones

All twelve are done (tags m1 to m12 carry the rationale). Since then work is
GitHub issues, released as 0.x.y and to the AUR. 1.0.0 is cut only when no pull
request and no issue outside the Later milestone is open. Translations after 1.0.

## Release

A release is three steps, because main only takes pull requests:

1. `tools/release.sh X.Y.Z` opens the pull request that bumps the version
   in CMakeLists.txt (the one source) and the PKGBUILD.
2. `--tag X.Y.Z`, after the merge, tags main. release.yml refuses a tag that
   disagrees with CMakeLists.txt, builds the pacman package and the binary
   tarball on Arch and attaches both, with SHA256SUMS, to a GitHub release.
3. `--checksum X.Y.Z` opens the pull request with the tag tarball's checksum
   in the PKGBUILD, which is then copied to the AUR.

Never tag by hand and never move a tag. CI builds the same files on every pull
request and on main, runs ctest and `tools/smoke.sh` (scripted sessions).
The rules on GitHub are files in `.github/rulesets/`, applied by
`tools/protect.sh`. simplex and C64UV carry the same files and scripts:
change all three together.

CI also runs ctest and the smoke sessions in an `-fsanitize=address,undefined`
build (tests/test_hostile.cpp is the input fuzz, tests/test_window.cpp the
whole window) and `tools/tidy.sh`: clang-tidy with the checks in .clang-tidy,
any finding fails. Before a release: a render with a light theme and one with
plain Fusion, and a soak of tabs while memory is sampled: it must plateau. `unshare
-Urm tools/screenshots.sh` re-renders the README screenshots.

## Non-goals

Plugins, theming beyond the platform theme, an embedded terminal, a search
index, translations before 1.0, dialogs, an in-process decoder, autoplay.

## Conventions

- No global state; pass tab state explicitly through signals and messages
- Errors are returned as a message (empty for success), not thrown,
  except on programmer error; GError is converted at the core boundary
- GObject handles live in unique_ptr with an unref deleter; no raw
  new / delete, no manual ref counting outside the wrappers
- core emits plain QObject signals; app never includes GIO headers; core
  never includes QtGui or QtWidgets
- Test filesystem ops against a temp dir with QtTest, never mock the
  filesystem; what needs the parts wired together goes in test_window
- A defect found while working on something else, pre-existing or just
  made, gets a GitHub issue first (gh issue create, label bug, the
  style of the open ones: what is wrong, then "Proposed:" bullets) and
  its fix closes the issue from the commit. One branch and PR per
  issue; a PR that builds on another is stacked on it
- Commit messages carry the rationale. This file holds rules, not history;
  keep it under 350 lines
