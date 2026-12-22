# Gifiles

Finder-style cross-platform file manager (macOS · Windows · Linux) built with Qt 6 Widgets, C++20,
with an embedded terminal that is wired to the file list. User-facing text is written in Korean
(the source language) and translated to English, Japanese and Simplified Chinese (see i18n below).
README.md describes features and shortcuts for users; this file is for whoever changes the code,
including the background behind non-obvious code and what is still unverified (end of this file).
No progress logs or diaries in the repo: a fact that will matter again goes into this file.

## Commit, push and deploy after every change

After local verification, **immediately commit your own changes, push to `main` and complete deployment without waiting for another request or confirmation**. This repository rule overrides the global push-on-request default.
If the remote is ahead, run `git pull --rebase` and retry. Never force push.
Verify the remote commit and follow the applicable CI and deployment workflows through completion.
Verify the published GitHub Release and update.json for app changes, or the Pages deployment for site changes. Markdown-only changes skip both workflows.

Git: public repo `github.com/zidell/gifiles` (GPLv3, `LICENSE`; MIT until 2026-10-05), branch `main`. GitHub Actions
(`.github/workflows/build.yml`) builds and runs all tests on Windows (MSVC), Linux (Ubuntu 22.04)
and macOS (universal) on every push; **every push to main that passes becomes release
`v0.1.<run number>`** (Windows zip, Linux AppImage, signed and notarized macOS zip once its secrets
exist, signed `update.json`) and the installed apps update to it (see Automatic updates below). So a
push to main ships to users: push only what passes locally. Pushes touching only `*.md` / `docs/`
don't build or release. The history is public now: new commits, no more rewriting. Check CI after
pushing (`gh run watch`); the Windows test logs are the `smoke-windows` artifact. Issues,
Discussions and Wiki are off: the README says requests aren't taken (fork under GPLv3).

## What the user wants (product principles)

- **"My own Finder"**: macOS Finder is the reference for behavior, naming and shortcuts (Space Quick Look,
  Return rename, ⌘↓ open, …). When unsure how something
  should behave, do what Finder does — unless a rule below says otherwise.
- **Cross-platform, native, light**: Qt Widgets, no web view (the user rejected ~100 MB idle web
  runtimes). Keep idle memory low; load heavy parts (media player, PDF, terminal shell) lazily.
- **Keyboard first**: every feature must be reachable from the keyboard.
- **The terminal link is the core strength** ("터미널과의 상호 호환이 강점"): list ↔ terminal must
  feel like one tool.
- **Speed over effects**: no fades or animations (Quick Look opens and closes at once, including
  before a video's first frame; the terminal folds at once). The user asked for this explicitly.
  macOS disables the panel animation in `MacWindow.mm`; this ThinkPad's KDE compositor suppression
  lives in `linux-kde-desktop-setup`, since KWin otherwise scales every decorated utility window.
- **Look**: modern flat design, dark-mode aware, subtle (stripes, dimmed secondary columns). The
  user dislikes a "공대스러운" (engineer-made) look.

## How to work with this user

- Answer in Korean, briefly. The user writes quick, informal Korean with typos; read for intent.
- **Developer-machine workflow is in `local/`** (gitignored, not in the repo): if `local/AGENTS.md`
  exists, read it and follow it (rebuild/relaunch after every change, signing).
- Messages often arrive mid-task, several at once; handle all of them, in one pass where possible.
- When a visual choice is genuinely ambiguous (e.g. "where should the color go?"), ask once with
  AskUserQuestion and ASCII previews; otherwise decide and say why in one line.
- Verify UI on real rendering with `GIFILES_SNAPSHOT` (below) and crop/inspect the PNG, not only
  offscreen tests. **Don't drive the user's live desktop** (System Events keystrokes, clicks):
  the Gifiles window is usually behind other windows and input lands in other apps.
- Report what was measured vs. only reasoned; say plainly what wasn't verified on a real screen
  (e.g. two-monitor behavior, real mouse drags).

## Workflow (every change)

1. Build and run the tests: `cmake --build build && ctest --test-dir build --output-on-failure`
   (configure once: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=$(brew --prefix qt)`;
   one suite: `./build/gifiles_<suite> [test names]`).
   **Every test is headless and must stay so** (the user works while they run): each suite includes
   `tests/Headless.h` first, which puts it on Qt's offscreen platform unless `QT_QPA_PLATFORM` is set;
   never launch the app or a real window from a test, never use `open` without `-g`.
   Put each test where it needs the least: logic without widgets (TOML, settings, quoting, helpers,
   RecentFolders, the CLI options — it runs the built app) in `tests/unit_core.cpp`; file operations
   and their undo in `tests/unit_fileops.cpp`; updates in `tests/unit_update.cpp`; one widget on its
   own (preview, terminal, sidebar, settings window, dialogs) in `tests/unit_widgets.cpp`; only what
   needs the whole MainWindow (keys across panes, tabs, the list ↔ terminal link) in `tests/smoke.cpp`.
   Add or extend a test for each behavior change. Coverage of all suites together:
   `scripts/coverage.sh` (instrumented `build-cov`; `scripts/coverage.sh show src/X.cpp` for lines).
2. Release build in `build-rel` (see README); on a developer machine, `local/` (above).
3. For UI changes, check real rendering (native icons, dark mode):
   `GIFILES_SNAPSHOT=<dir> build-rel/Gifiles.app/Contents/MacOS/Gifiles <folder>` saves
   list/gallery/column screenshots of the first window (first row selected in list) and quits.
   On macOS it runs in the background (`macStayInBackground`: never activated, the user's focus
   stays), so windows render as inactive; `GIFILES_SNAPSHOT_FOREGROUND=1` when active colors matter.
   Put scratch output in the session scratchpad, not in the repo. `sips -c H W --cropOffset Y X`
   crops; a tiny Swift script with `NSBitmapImageRep.colorAt` can sample pixel colors.

Dependencies (macOS): `brew install qt cmake ninja libvterm pkgconf`.

## Rules that are easy to break

- **Tab accessibility:** `AccessibleTabs` installs a public Qt factory before MainWindow creates
  its terminal tab bar (the browser's internal one-page QTabWidget stays hidden). Qt's built-in QTabBar provider exposes synthetic tabs and two
  scroll buttons but omits real close buttons. Our shared provider keeps tab selection/press
  semantics and exposes real direct child widgets with their own geometry/actions and parent.
  Only synthetic tab IDs are owned/deleted by the provider; actual button interfaces remain
  QObject-owned. The widget regression checks selection, close hit-testing/action, moves and
  removal. This is common to macOS/Windows/Linux; native desktop verification is on macOS.

- **Signing:** sign the macOS Release app with a fixed identity (`GIFILES_SIGN_IDENTITY`, bundle id
  `dev.zidell.gifiles`). macOS ties Full Disk Access to the signature; the linker's ad-hoc signature
  changes every build and makes macOS ask for folder access again.
- **User keyboard settings:** Before changing shortcut handling, trace the key the OS actually
  delivers and check the user's active config.toml bindings, including reassigned and cleared keys.
  Prefer secondary bindings in the user's config for a personal remap. For example, this Linux
  keyd layout sends Ctrl+Home/End for Ctrl+Up/Down. Verify file navigation and text editing
  separately, including rename, search and terminal focus.
- **Shortcut keys:** in Qt, "Ctrl" is ⌘ on macOS and "Meta" is the Control key. Give every shortcut
  explicitly per platform; don't rely on `QKeySequence::StandardKey` (offscreen tests use generic
  bindings, and a sequence registered twice is treated as ambiguous and silently ignored —
  the `shortcutsAreUnique` test guards this). The terminal toggle defaults to Cmd+J on macOS
  and Ctrl+J on Windows/Linux.
- **Deleting:** the app never deletes permanently. Removal goes to the trash (`QFile::moveToTrash`);
  "replace" in a name conflict trashes the old item. Every file operation records an `UndoRecord`
  (FileOps) so ⌘Z / ⇧⌘Z work; new operations must do the same (add a `Step` kind if needed, with
  both directions in `replay`).
- **Settings live in `config.toml`** (`Settings`, policy:
  github.com/zidell/agent-configuration-accessibility): every preference, the shortcuts, sidebar
  favorites and "항상 이 앱으로 열기" apps. Each item is in the schema in `Settings.cpp` (`items()`)
  with its description, type, range/choices and default, and the app writes the whole file with
  those comments on every change; a file edited outside the app is re-read at once (watcher), a
  wrong value is reported (`App::showConfigProblems`) and the old value kept. A new preference
  goes into `items()` — never straight into `QSettings`, which only keeps state (session,
  window geometry). `packaging/readme.txt` (shipped in the bundle / next to the .exe / in the
  AppImage) and `--help`/`--config-path`/`--print-config`/`--print-default-config`/`--check-config` (`main.cpp`,
  before the GUI starts) must stay in step with it. Tests use `GIFILES_CONFIG_DIR`.
- **Shortcuts:** the built-in keys of every menu action are listed once in `Shortcuts.cpp`
  (`entries()`, menu order, per platform); `MainWindow::act(title, fn)` registers the action by its
  menu title. The user's keys are `[shortcuts]` in config.toml (Settings → 단축키, "재지정"
  opens `KeyCaptureDialog`: it captures every key, Return/Esc included, so only its buttons close it;
  a key another action holds is named in small red text but can still be assigned — it moves over,
  since a key on two actions works for neither; the page's 초기화 / 전부 제거 act on all shortcuts and confirm first). App-defined keys outside actions also live in the same registry with a UI context (files,
  preview, terminal, sidebar, search, path, rename, menu). Conflict detection respects those contexts.
  Defaults follow macOS, with ⌘ represented by Ctrl on Windows/Linux, on every platform (Windows
  too: Return renames, Ctrl+Down opens — no Windows-only keys). A ` key also answers to ₩.
- **"선택한 항목들…" commands:** config.toml `[selection_menu] commands`, each `{ id?, label, key, extensions?, terminal,
  command }` (per-platform defaults in `Settings.cpp`: `new_folder` quiet, `zip` and `ai` interactive).
  `extensions` is a comma-separated list (case-insensitive; optional leading `.` / `*.`); omitted, blank or `*`
  allows every item including folders. Otherwise every selected item must match (ordinary folders never match).
  `Settings::selectionCommandMatches` governs both menu visibility and execution. The
  built-in ones (with `id`) can be edited but not removed (`withBuiltins` puts a missing one back; the page's
  삭제 is disabled for them). `MainWindow::runSelectionCommand` → `runCommandNow`: `terminal = true` →
  `runInTerminal` (dedicated embedded one-shot PTY, with the real shell exit status), `false` →
  `runQuietly` (QProcess: login shell `-l -c`;
  PowerShell `-EncodedCommand` with `$ErrorActionPreference = 'Stop'`). Each background command or
  file job streams to its own read-only terminal tab. These tabs belong to the window and stay accessible
  when browsing other tabs. Ctrl+C or × requests cancellation (a Unix process group, a Windows job object,
  or a FileOps cancellation flag). Interactive task terminals take ordinary input, including Ctrl+C,
  and their × sends Ctrl+C. Selection commands close their task tab on success and leave failures for inspection;
  file jobs close their task tab whenever the job finishes, including failure and cancellation. A failure opens a warning with the first
  reason visible and all reasons in its details; it also remains in the status message and debug log.
  Copy/duplicate show byte-weighted progress and stage unpublished output in the destination directory.
  Successful commands select the new items they created.
  Placeholders are filled by `TerminalWidget::expandCommand`, every value quoted by `TerminalWidget::quoteWord`
  ($'...' with control characters escaped; PowerShell "..." with backticks, typographic quotes escaped too):
  never paste a path into a command any other way. `{prompt}` asks with `MainWindow::askLine` (a one-line box centered on the window).
  The ⌃⌘N built-in stays (undoable). The old `[ai]` table and the old AI button's shortcut are gone; `[ai]` is ignored without a warning.
- **Context-menu letters:** `showContextMenu` gives every item a configurable key shown as "(O)" by default (Windows
  conventions, listed in README) and `MenuLetters` runs it on that key (a Korean 2-set jamo counts as its
  key; a submenu opens with its first item chosen). The shared actions' texts are restored when the menu
  hides. User commands use their own `key`.
- **Front window and ⌘W:** on macOS the menu bar sends keys to the main window's actions while Settings,
  Get Info or Quick Look is in front; the close actions close that front window first (`closeFrontWindow`).
- **New window:** ⌘N / Ctrl+N is application-wide, including while the embedded terminal has focus,
  and opens at the current browser's folder. The removed `general.new_window_opens_home` setting
  is accepted silently for old config files but has no effect.
- **i18n:** every user-facing string is `Gifiles::tr("한국어")` (context `Gifiles`, `Util.h`); never a
  bare `QStringLiteral` with Korean. Menu actions keep their Korean title as id (`act(id)`,
  `Shortcuts::entries()`, config.toml `[shortcuts]` keys) and show `Gifiles::tr(id)`; tables of ids
  use `QT_TRANSLATE_NOOP("Gifiles", ...)`. After changing text run `scripts/i18n.sh` (lupdate +
  lrelease), fill the new entries in `i18n/gifiles_{en,ja,zh_CN}.ts` and commit the .ts and .qm
  (builds embed the .qm and don't need Linguist; `translationsLoad` fails on unfinished ones).
  Language: config.toml `general.language` (system → ko/ja/zh/en by the system languages,
  English otherwise), applied at start (`main.cpp installTranslations`). Tests run untranslated.
- **Debug log** (`Log`): while the app runs from this checkout (the build machine), `main.cpp`
  writes `logs/gifiles-YYYY-MM-DD.log` (gitignored, 7 days kept): keys, actions with the state
  before/after, navigation, jobs and errors, dialogs, config reloads, Qt warnings. Typing in text
  fields and the terminal is only counted. Use it to analyse what the user reports.
- **Copy/paste:** both conventions work together: Mac (⌘C, then ⌘V copies / ⌥⌘V moves) and
  Windows (Ctrl+X then Ctrl+V moves). Cut items are dimmed until pasted.
- **Terminal ↔ list:** the terminal cd's with the browser only when the shell is idle and the
  command line is empty (otherwise it waits, or opens a new terminal tab — see Terminal tabs); items dragged onto the terminal are typed in as
  quoted paths (selecting alone never touches the command line, and the drop is always a copy
  action so the list never moves the files); the shell's own cd moves the browser. Never send
  input that could clobber a half-typed command (`m_typed`, `Pty::isShellIdle`).
- **No file-browser tabs:** every window owns one `BrowserTab`; its internal one-page `QTabWidget` is only a
  layout container and its bar stays hidden. There is no create/close/number/drag/merge file-tab path. ⌘1–⌘3
  (Ctrl elsewhere) select gallery/list/columns. Older multi-tab sessions restore only their current valid folder,
  and command-line folders open as separate windows. ⌘W closes the window; terminal tabs keep their own ⌘W.
- **Terminal tabs:** the panel's bar holds Chrome-like tabs (`m_termTabs` + the browser's stack, same
  order). A browser folder change goes to its current terminal tab (`MainWindow::terminalFollow`): idle →
  cd; a program running in it (`TerminalWidget::isBusy`, after the shell's first prompt) → a new
  tab opens at the folder; only a half-typed line → wait (never a new tab: the drag-paths workflow
  types a command, then browses). Tabs opened for the browser never take the keyboard. Switching terminal
  tabs moves the browser to that shell's folder; only the current terminal tab's own cd moves the browser.
  Qt reports Shift+Tab as Backtab; `Shortcuts::matches` normalizes it so forward and backward tab
  switching both reach the window action instead of being swallowed by the terminal.
  ⌘T/⌘W/⌃Tab act on terminal tabs while the terminal has focus (Ctrl+T/W inside the
  terminal on Windows/Linux, matching the Mac defaults; users can reassign them). ⌘1–⌘9 (Ctrl on Windows/Linux)
  select a terminal tab by number while the terminal is focused. In the file view the first three numbers change
  the file view mode. `Pty` closes the master before
  waiting for the shell (waiting first hung on a shell with a running program).
- **Terminal panel:** its header bar always stays at the bottom; folding hides the terminal and
  gives the space to the list (`setTerminalHeight(kTermHeaderHeight)`); dragging the folded edge
  up unfolds at that height, dragging an open one down to the bar folds it. No animation.
  The expand button / Cmd+Shift+J (Ctrl+Shift+J elsewhere) hides the file content above the
  terminal; returning restores the normal height (`m_termHeight`, never the full height).
  Moving focus to files restores the content. `terminalExpanded` is saved separately in the session.
- **Default terminal and startup:** `terminal.app` defaults to `internal`; `TerminalLauncher`
  discovers supported installed apps and builds separate argv/cwd for each platform. External apps
  open only on explicit terminal requests, never on folder following or session restore. Selection
  commands run in Gifiles-owned task tabs so their lifetimes can follow the command.
  `terminal.startup_command` is queued through
  the embedded terminal's ready/idle/empty-line checks once per user-created shell; unfolding never
  reruns it. Explicit selection commands replace startup, and tabs created automatically by
  `terminalFollow` skip startup so browsing cannot spawn repeated AI programs. Panel state APIs
  remain embedded-only. macOS Terminal opens a quoted, owner-executable temporary `.command` file
  that removes itself before starting the shell; no AppleScript is used.
- **Terminal text:** libvterm marks the right half of double-width characters with 0xFFFFFFFF —
  skip those cells; macOS file names are NFD, so compose cell text to NFC before drawing.
- **Terminal mouse and IME** (same rules as tuidock's own terminal): over a program that takes the mouse, a left
  press is held until release — released in the same cell it goes as press + release with its modifiers, dragged
  to another cell it becomes a text selection (Shift no longer means "select": Shift-click reaches the program,
  e.g. Ginote's range selection). Option, right and middle presses go at once (Option also passes drags);
  Shift-right-click still opens the 복사·붙여넣기 menu. **Exception:** a full-screen (alternate screen) program that
  asks for drags (1002/1003, Claude Code's `tui = "fullscreen"`) gets the left button at once, drags included: it
  selects and scrolls its own text, and a selection drawn here can't follow its scrolling (the user chose this,
  2026-10-08); Option-drag selects here there, and the wheel sent to such a program clears that selection. A program that
  announces drag zones with OSC 7790 `x,y,w,h;…` (screen cells, empty clears; tuidock's sequence — Ginote TUI sends its
  sidebar border and open note's text) gets only the left drags pressed inside them (Shift or Option selects); everywhere
  else a drag selects here. Leaving the alternate screen forgets the zones (`m_dragZones`, `programTakesDrag`). In the
  history, a dragged selection follows the wheel and scrolls by itself past the top/bottom edge (`m_dragScroll`). The report has no ⌘ bit, so ⌘-click goes as Ctrl-click.
  The IME's composing text is drawn at the cursor's last *shown* position (`m_markedAt`): Bubble Tea hides the
  cursor while repainting changed cells, and following it would flash the text in the sidebar. A click commits
  the composing text itself (`commitPreedit`) and drops the IME's late commit of the same text (Gureum's is async).
- **AI:** there is no toolbar button any more (removed at the user's request); AI is the selection
  menu's built-in `ai` command. `{prompt}` is asked in a small one-line box centered on the window
  (`askLine`).
- **Automatic updates** (`Updater`): only builds configured with `GIFILES_UPDATES=ON` (CI's
  packages; `main.cpp` calls `Updater::allowUpdates()`) check `releases/latest/download/update.json`.
  `update.json.sig` must verify (Ed25519, TweetNaCl in `third_party/tweetnacl`) against `kPublicKey`
  in `Updater.cpp`; the private key is the repo secret `UPDATE_SIGNING_KEY` (copies: `local/update-signing-key.pem` on
  the developer's Mac and a backup the user keeps outside it; never in git) — the release job refuses a key that doesn't match
  `kPublicKey`, and changing the key strands every installed copy. The asset's size and SHA-256 must
  match; on macOS the unpacked app must also satisfy the codesign requirement (identifier
  `dev.zidell.gifiles`, team AF68GKBM82). A verified download waits in the cache; the toolbar shows
  업데이트, and on quit (or that button) a helper script (`Updater::writeHelper`: sh / PowerShell)
  waits for the process to exit and swaps the app in (copy beside, rename old away, rename new in,
  restore the old on failure). Off: builds by hand, Linux without `$APPIMAGE`, a folder the app
  can't write, `general.auto_update = false` (automatic checks only). Tests never update (they don't
  call `allowUpdates`); `tests/unit_update.cpp` runs the whole flow against file:// releases.
  macOS packages need the secrets (same names as the user's other apps) `APPLE_CERTIFICATE`
  (Developer ID .p12, base64; copy in `local/developer-id.p12`), `APPLE_CERTIFICATE_PASSWORD`,
  `APPLE_ID` + `APPLE_PASSWORD` (app-specific password, for notarytool), `APPLE_TEAM_ID`; without them
  no macOS asset is published and Macs simply see no update.
- **System preview:** what Qt can't draw goes to the OS (`SystemPreview`): office documents first
  (`isOfficeDocument`, before the text view), then anything that would end as an info card. macOS embeds
  `QLPreviewView` in a window container (a key monitor takes the keyboard back from it so Space/Esc/arrows
  still reach Qt); Windows hosts the extension's `IPreviewHandler` in a native child (not tried by hand);
  Linux converts office files to PDF with LibreOffice (`convertWithOffice`, cache, own profile). Offscreen
  there is none. Qt's `grab()` can't see the native view: `GIFILES_SNAPSHOT_QUICKLOOK=<file>` (with
  `GIFILES_SNAPSHOT`) saves `quick-look.png` through `screencapture`.
- **Folder tree** (\`, `FolderTree`): the index is built off the GUI thread and cached
  (`CacheLocation/folder-tree-<hash of the options>.bin`); it is in memory only while a panel is open (+2 min).
  Only `main.cpp` calls `prefetch()`, so tests never scan the drive (they set `folder_tree.roots`). Network, FUSE
  and virtual mounts are never crossed unless listed as a root (one NFS mount took 5 minutes). On macOS without
  Full Disk Access, Desktop/Documents/Downloads and other apps' containers are scanned only after the browser opened
  them (`noteVisit`), so a background scan never makes macOS ask. The keys inside the panel are fixed
  (`FolderTreePanel::eventFilter`, listed at its bottom) and not in the shortcut registry, at the user's request;
  only the ` that opens it is a menu action. **Indexing is automatic; ⌘R is only the fallback** (the user's
  rule): on macOS the cache stores the FSEvents journal point (`FolderIndex::Journal`) and `FolderTree::watch`
  replays the changes since then (also those made while the app was off) and follows them live, re-reading only the
  folders reported (`FolderIndex::update`); a full scan only without a cache, after a journal reset, more than
  `kMaxReplay` events behind, or on ⌘R (`reindex`). Elsewhere the timed rescans stay. ⌘D picks the drive
  (`FolderTree::setDrive`, until the app quits). The panel is NCD's blue screen (`#142d7f`, white text, a light cyan bar) in both light and dark mode (`Theme::Colors::tree*`).
- **Archives:** opening a .zip/.tar.* etc. expands it next to the archive inside Gifiles
  (`Job::Extract`, undo trashes the result) unless the user set "항상 이 앱으로 열기" for it.
- **Quick Look rendering:** move/resize events freeze preview updates and its outer layout until
  200 ms without geometry changes, then apply the final size. The 400 ms size-state save stays separate.
  Videos feed a black frame with a centered 18 px spinner into the native video surface until the first valid frame,
  during loading/buffering/stalls and while the macOS resume seek settles; video errors show the backend reason.
  A separate decoder sink keeps real frames apart from spinner frames. Never hide QVideoWidget while
  waiting: AVFoundation can stop frame delivery, including after a source switch.
- **Quick Look size:** until the user resizes it, images/videos use their natural size and text, PDF and
  other content use a 900×680 base (`preview.quick_look_doc_scale`); sound starts at 520×260. Once the user
  drags the edge or presses + / −, that actual window size is stored as window state (`QSettings`
  `quickLook/size`) and every following image, video, document and sound keeps it, including a video before
  its first frame arrives. The old per-kind config widths/heights are accepted silently but removed. A media
  drag also updates its original-relative `preview.quick_look_scale`; + / − changes the shared window and the
  media scale or document text scale together. Arrow keys in a gallery are forwarded unchanged so its current
  row/column layout chooses the next tile; list and column views keep previous/next normalization.
  Shift+↑ / Shift+↓ while Quick Look is open extends the file view selection and previews its moving
  current item. Volume (`preview.volume`) is a slider in the media controls, remembered; a click on the seek or volume bar
  jumps there (`jumpOnClick`); ← / → seek 5 s while sound or video is shown (↑ / ↓ still move the selection).
  The file last played goes on where it stopped when shown again (Quick Look closed, or another file
  shown in between); played to the end, or the browser left its folder (`forgetPlaybackOutside`) → from the start.
  macOS always uses Qt's AVFoundation backend (`PreviewWidget::chooseMediaBackend`, also in the tests): Qt's
  own packages, which CI ships, would pick FFmpeg, where the resume below never goes on.
  On macOS a fresh file seeks only to whole seconds (Qt's AVFoundation player), so `beginResume` seeks to
  the second, plays unseen and muted until the position moves, then seeks to the exact spot.
  Before the user chooses a shared window size, images/videos open at their own size times the
  remembered scale (config.toml `preview.quick_look_scale`, 100% by default), capped at 90% of the
  monitor **the browser window is on** (never the panel's own `screen()`), along the side that
  reaches the edge first. Afterwards the window stays fixed and each new image/video is fitted
  as large as possible inside it, enlarging small originals too (`ZoomArea::setFitLimit`); + / − or
  ⌘+ / ⌘− change the window in 5% steps.
  A click toggles 100% (magnifier cursor shows
  the direction; cursors are reset when the window hides — macOS kept the magnifier). The details
  line shows the resolution. No open/close animation.
- **UI size:** ⌘+ / ⌘− / ⌘0 scale the application's font, stylesheet metrics and fixed chrome
  (`view.font_size`, 0 = system); list rows are 24 px at the default size. With the terminal focused,
  those keys still change only its own font. Gallery icon size is ⌥⌘+ / ⌥⌘− and the slider.
  Gallery folder/file icons themselves fill that requested size; a native icon engine's 16 px
  fallback is cropped to its visible pixels and enlarged, not left centered at list-icon size.
- **Rename editor:** its text starts exactly where the name is drawn (`ItemDelegate::updateEditorGeometry`,
  `QLineEdit#renameEdit` has no padding), so nothing moves when editing starts or Return commits.
  `GIFILES_SNAPSHOT` also saves `*-rename.png` (and `terminal.png`, `folder-tree.png`) to measure it.
- **List rows:** stripes, hover and selection are painted as one rounded pill per row in
  `FileTreeView::drawRow` (QSS item backgrounds are transparent, `show-decoration-selected: 0`),
  so the fold chevron area never splits from the row; each pill leaves a 1px gap below it so
  adjacent selected rows stay separate (rows are 24 px, `kRowHeight`). Names are colored by extension in every view
  (`ItemDelegate::nameStyle`; `Theme::fileColor` / `Theme::folderColor` (bold, packages count as files) read
  config.toml `[file_colors]`, defaults from Mdir III — see Background; colors are given for dark mode and
  light mode derives them with `Theme::lightModeColor`, never a second setting);
  a selected row/tile in an active view is filled with the item's own color (`ItemDelegate::selectionColor`, `file_colors.selection`);
  on macOS the views' text is `QFont::Light` (Qt's grayscale font smoothing can't be turned off and makes Regular look
  semi-bold; 350 renders as Regular);
  date/size/kind are text at 0.5 opacity; long names elide in the middle.
- **Per-folder view memory:** mode, sort, column sizes and icon size are saved per folder
  (`folders.ini`) only on real user changes; tests reset the scratch folder in `init()`.
- **Gallery scrolling:** all file views use pixel scrolling so touchpad deltas stay one-for-one.
  `setIconSize` gives the gallery scrollbar a text-line-sized single step (`fontMetrics().height() + 6`):
  a discrete wheel notch moves the platform's configured number of list-like lines, not a whole tile row.
  Recompute it when either icon size or file-view font changes. Gallery zoom is part of the folder preferences;
  leaving and returning restores that folder's slider and icon size.
- **macOS protected folders:** don't read inside Desktop/Documents/Downloads unless the user opens
  them (e.g. the sidebar uses drawn glyphs, not the folders' own icons) — that triggers permission
  prompts at launch.
- **Include path:** `src` is an INTERFACE include dir only. On case-insensitive macOS a `-I src`
  makes `<util.h>` (forkpty) resolve to `src/Util.h`.
- **Look:** colors come from `Theme::colors()` (light/dark, system accent); icons are line glyphs in
  `Theme.cpp` (SVG has no #AARRGGBB — use stroke-opacity). Don't hard-code colors in widgets
  (exception: the magnifier cursor, black/white so it reads on any image).
- **Recent folders** (`RecentFolders`): only work counts, never browsing — a new undo record
  (`App::recordDone` → `noteRecord`), a file opened (`OpenWith::open` / `openWith`), a selection command
  (`runCommandNow`), a line entered at the shell's prompt (`TerminalWidget::commandEntered`; `cd`, `ls` and
  other looking/moving commands don't count, `isNavigationCommand`). A new kind of work notes its folder
  there too. The list is state (QSettings `recent/folders`, 50 kept); how many show is
  config.toml `sidebar.recent_folders` (0 hides the section). "위치" is no longer always the second
  section: find sections by title. Favorites and recent paths follow a target renamed or moved by
  Gifiles, including undo/redo and descendants of a moved folder. Local paths renamed externally in
  the same parent are matched by filesystem identity; deletion is reflected at once. Remote/FUSE
  paths are never watched or probed and follow only Gifiles' own operation records.
- **Packages on macOS:** `util::isPackage` asks `NSURLIsPackageKey` (`macIsPackage`), never
  `QFileInfo::isBundle()`: that makes a CFBundle on the GUI thread, which raced with the CFBundles Qt's
  file-info thread makes for the same folders and crashed in `CFBundleGetIdentifier`.
- **Tests must pass on all three platforms:** use the per-platform key modifiers at the top of
  `tests/smoke.cpp` (`kTerminalMods`, …), `np()` for paths as the shell prints them, and no Unix-only
  tools on Windows. In CI no temp dir is special; jobs finish later than locally, so wait for a
  job's result (selection, undo record), not just for files to appear.
- **Tests:** they share one window and run in order; earlier tests can change global state
  (sort order, default mode, terminal). Make new tests robust to that (set the mode/selection
  they need, use their own subfolder, clean up). Use `QPointer` for widgets that delete on close.

## Layout

| Path | Role |
|---|---|
| `src/App` | windows, app-wide undo history, session save/restore, cut state |
| `src/MainWindow` | menus, shortcuts, toolbar, sidebar, tabs, terminal panel and its tabs, AI popup, file operations |
| `src/BrowserTab` | a window's file browser: list (tree) / gallery / column views, history, selection, per-folder view memory (`folders.ini`) |
| `src/FileProxy` | folder-first natural sorting, search filter, Korean columns, drop routing |
| `src/FileOps` | background copy/move/trash/duplicate/extract with undo records |
| `src/ItemDelegate` | row/tile painting, name colors, thumbnails, Finder-style rename editor |
| `src/Preview` | preview widget, `ZoomArea`, the Quick Look window |
| `src/SystemPreview*` | the OS's own preview of office documents & co. (macOS Quick Look, Windows preview handlers) |
| `src/TerminalWidget`, `src/Pty*` | libvterm terminal, pty (forkpty / ConPTY), list integration, queued commands |
| `src/Sidebar`, `src/PathBar` | favorites, recent folders & volumes, breadcrumb / go-to-folder |
| `src/RecentFolders` | the sidebar's "최근 폴더": folders where something was done (QSettings state) |
| `src/FolderIndex`, `src/FolderTree` | the NCD-style folder tree (\`): index of every folder (scan, search, cache file), background scans, the panel over the whole window |
| `src/Settings` | preferences in config.toml (schema, load/watch/save, check) and the settings window (⌘,: 일반/보기/모양 및 색상/미리보기/터미널/선택 항목 메뉴/단축키) |
| `src/Shortcuts` | built-in keys of the menu actions, the user's keys, rebinding |
| `src/Toml` | the small TOML subset config.toml uses |
| `src/Log` | debug log of user actions (dev machine only) |
| `i18n/`, `scripts/i18n.sh` | translations (en, ja, zh_CN; Korean is the source) and their refresh script |
| `packaging/readme.txt` | installed guide to the settings (bundle Resources, next to the .exe, AppImage share/doc) |
| `LICENSE`, `packaging/licenses` | MIT for Gifiles; notices and texts for what the builds ship (Qt LGPLv3 dynamically linked, FFmpeg, libvterm, D2Coding OFL), copied next to readme.txt — keep them in step when a bundled library changes |
| `src/Updater` | automatic updates: signed update.json, download + checks, the swap helper |
| `third_party/tweetnacl` | TweetNaCl (public domain), Ed25519 verification of update.json |
| `src/Foreground*` | an opened app comes to the front, also when it hands the file to its running instance (Windows: foreground right + follow its window; Wayland: activation token; macOS does it itself) |
| `src/OpenWith*` | "다음으로 열기" app list and remembered per-extension apps |
| `src/Permissions` | macOS Full Disk Access guide |
| `src/Theme`, `src/MacWindow.mm` | stylesheet, colors, glyphs, file colors; macOS title bar, window animation |
| `tests/smoke.cpp` | end-to-end tests driving a real window with synthetic input, run on all three platforms in CI |
| `tests/unit_widgets.cpp` | single widgets without a MainWindow: preview, media, terminal, sidebar, settings window, "다음으로 열기" |
| `tests/Headless.h`, `scripts/coverage.sh` | every suite on the offscreen platform; coverage of all suites together |
| `tests/unit_fileops.cpp`, `tests/unit_core.cpp`, `tests/unit_update.cpp` | windowless tests: file operations and undo; TOML, settings, command quoting, helpers, the CLI options; automatic updates |
| `third_party/libvterm` | vendored libvterm 0.3.3, built where no system package exists (Windows, Linux CI) |
| `packaging/icon` | app icon: `gifiles.svg` is the source; `.icns` (macOS bundle) and `.ico` (Windows, via `packaging/windows/gifiles.rc`) are rendered from it — re-render both when it changes |
| `packaging/fonts` | the terminal's default font D2Coding 1.4.0 Regular/Bold (SIL OFL 1.1, `packaging/licenses/OFL-1.1.txt`), a Qt resource of `gifiles_core` registered on the first terminal (`TerminalWidget::bundledFont`); empty `terminal.font_family` means it |
| `packaging/linux` | .desktop file for the AppImage (icon from `packaging/icon`) |

## Status

Built and used daily on macOS. Windows and Linux build and pass the tests in CI (offscreen
platform) and ship as release artifacts, but have not been tried by hand on a real desktop yet
(ConPTY terminal, the system "Open with" dialog, PowerShell quoting, Recycle Bin restore on
Windows; `gio` app list, AppImage on various distributions on Linux).

## Background (why the code is the way it is)

Facts that keep someone from undoing a fix or redoing a measurement. Add to it when a reason will matter
again; leave out what only mattered once.

- **Rejected approaches:** a Go TUI came first (no real drag-and-drop or media in a terminal); web stacks
  for their idle memory. A built-in zip job was dropped because Windows `tar.exe` wrote Korean archive
  names as `??`; the `zip` selection command (PowerShell `Compress-Archive` on Windows) replaced it. For
  office previews LibreOfficeKit (~300 MB), OpenXLSX/DuckX, pandoc and a web view were weighed and dropped
  in favor of the OS preview. Sparkle/WinSparkle/AppImageUpdate were dropped for one `Updater` with a
  signed `update.json` (three systems and keys for one job; the signature means a stolen release token
  alone can't ship an update).
- **libvterm 0.3.3 patches** (`third_party/libvterm`, the build default for that reason): the resize abort
  on a clipped wrapped line (inclusive cursor bound) and SGR 2 faint (`VTERM_ATTR_DIM`,
  `VTermScreenCellAttrs.dim`, `VTERM_HAS_DIM`; upstream drops it, so Claude Code's dimmed hints came out at
  full brightness).
  Faint text is drawn halfway to the background, before the 3:1 readability step.
- **Remote folder icons on macOS:** Qt's native file icon lookup runs on the GUI thread during
  `QFileSystemModel::fileSystemChanged` and does synchronous realpath/statfs/NSWorkspace calls.
  Slow SSHFS through fuse-t/NFS can leave the whole window unresponsive during a transfer.
  `BrowserIconProvider` and navigation folder icons use generic icons on non-local mounts;
  classify paths with the cached `getfsstat(MNT_NOWAIT)` mount table, never by probing the share.
  Folder loading belongs to each BrowserTab and ends only on its own directoryLoaded (including
  empty folders); file-job elapsed time stays visible independently of folder loading.
- **Qt file watching:** `QFileInfoGatherer` (qtbase 6.11) skips `watchPaths` for a folder already queued,
  while `setRootPath` unwatches the old root at once; going into a folder and straight back while the
  file-info thread is busy left it unwatched for good. `BrowserTab::m_folderWatch` + `relistIfStale`
  (log: "model stopped following") cover it; `folderKeepsFollowingChangesAfterQuickReturn` reproduces it.
- **config.toml on Windows:** the app's own save can fail while the file is held a moment; the retry
  reads the file first and loads an outside edit made in between instead of writing over it
  (`failedSaveRetryKeepsOutsideEdit`). Unchanged `file_colors.groups` / `sidebar.favorites` are written
  commented out so later default changes still reach the user.
- **BetterTouchTool / accessibility:** Qt's `accessibilityHitTest:` returns nil over item views (108 of 144
  points failed on a real window); `macFixAccessibilityHitTest()` (MacWindow.mm) falls back to the window.
  Removing it breaks modifier-drag window tools.
- **Qt 6.11.2 Cocoa accessibility ownership:** synthetic rows, columns and placeholder cells borrow
  the table ID. Qt incorrectly deletes that ID during array cleanup and placeholder deallocation,
  destroying the table during cell-cache reset (Gikey hint click → terminal tab → folder navigation
  crashed in `QAccessibleCache::deleteInterface`). `macFixAccessibilityOwnership` guards both cleanup
  paths, only on Qt 6.11.2; real cells still own and delete their IDs. Same-count model rebuilds
  while accessibility is inactive can leave stale Cocoa cells with zero frames. The guarded
  accessibilityRows hook detects invalid materialized cells and resets both the C++ cell cache
  and Cocoa row/column arrays. DataChanged must retain valid cells at matching row/column indices;
  rebuilding them on selection changes destroys identities still cached by AX clients. Synthetic
  rows/columns/placeholders also need distinct identity despite borrowing one table ID. Actual
  rebuilds notify AX clients that the table layout changed. Forced core-cache reset briefly
  suppresses Qt update-handler dispatch: deleteInterface emits ObjectDestroyed before removing
  the ID, and Cocoa would recreate a native cell from that dying interface and reenter the cache.
  Restore the previous handler before native rebuild/notification; native invalidate still emits
  its own Destroyed notification. The regression checks suppression and handler restoration.
  Keep this in the provider; consumers
  must never guess row geometry. The offscreen
  `macos_accessibility` regression loads the Cocoa provider without showing desktop windows.
- **Colors:** file colors start at OKLab L 0.78 (equal HSL lightness looked unequal in weight), then the
  user tuned emphasis (2026-10-08: programs #00FF09 and scripts #F7D800 brighter, pictures #7EB206 and sound #C47623
  dimmer); light mode mirrors the lightness, L = 0.52 − 0.6·(L_dark − 0.78) clamped to 0.42–0.62
  (`Theme::lightModeColor`; one flat L 0.52 erased the emphasis); the selection bar is the accent at L 0.42 dark /
  0.88 light (`Theme::nameSelectionColor`); Linux dark selection uses 68% of the accent RGB. Defaults come
  from Mdir III 3.10's own files (`M.CFG`, `M.DOC`), regrouped by purpose.
- **Linux weights and buttons:** bold names (folders, BoldNames) use SemiBold off macOS
  (`ItemDelegate::nameBoldWeight`): Bold in Pretendard/Noto Sans reads far heavier than on the Mac. Default
  buttons on Linux fill with `Theme::fillUnderWhite(accent)` (4.5:1 under white; Breeze's #3DAEE9 is too light).
- **Fonts on macOS:** Qt's CoreText path always applies grayscale smoothing; no setting changed a pixel, so
  the file views use `QFont::Light` (renders like Regular).
- **Folder tree numbers** (developer's Mac, Release): 115 600 folders scanned in 8.3 s, cache load and
  searches 1–2 ms, ~30 bytes a folder. FSEvents replay costs 2.6 s per 1 M events, so past `kMaxReplay`
  (3 M) a full scan is quicker. One fuse-t NFS mount alone took 331 s, hence no crossing of network/FUSE mounts.
- **Idle memory:** ~82 MB phys_footprint for one window, 46 MB of it Qt's three window-sized IOSurface
  buffers. Untried: releasing them while hidden/minimized.
- **Media on macOS:** pinned to the AVFoundation backend; Qt 6.10 (what CI ships) reports BufferedMedia
  before the file is seekable and gives video frames no time, both handled in the resume code.
- **CI quirks:** Qt's XDG trash needs `~/.local/share` to exist; Linux `/bin/sh` is dash (tests use bash);
  offscreen keeps the last modifiers between synthetic events; a deployed Windows Release folder needs
  `QT_QPA_PLATFORM_PLUGIN_PATH` pointed at the toolchain's `plugins/platforms` for offscreen runs.
- **Repo history:** the repo went public with one squashed commit (2026-10-03); the earlier commits are only
  in the macOS checkout's `local/gifiles-history-2026-10-03.bundle`.
- **Landing page** (`site/`, GitHub Pages at zidell.github.io/gifiles; no custom domain: files.gitools.net was dropped, don't add a CNAME): downloads
  read `releases/latest` in the browser. Screenshots come from `GIFILES_SNAPSHOT` on a generated demo folder
  with `HOME`, `CFFIXED_USER_HOME` and `GIFILES_CONFIG_DIR` pointed at a scratch `Users/demo` (no real paths
  or machine name), resized to 1600 px and pngquant'ed.

- **Logging editor lifetimes:** a rename editor can be destroyed before the 1.5 s typing flush.
  `Log::Watcher` keeps a QPointer for identity and captures its name while alive; the timer must
  never dereference a saved raw widget pointer. The widget regression destroys both the old and
  replacement editor before flushing and checks that typed text stays private.
- **Remote UI metadata:** on macOS `util::userVolumes`, `volumeRoot` and `availableBytes` use
  `getfsstat(MNT_NOWAIT)`, including sidebar polling, status and column roots. Breadcrumb parents
  are lexical; folder view keys skip remote canonicalization. BrowserIconProvider must override
  both icon() and type(): Qt's default type() uses QMimeDatabase, which still stats/opens remote
  files on the GUI thread after a generic icon was returned (confirmed by live sampling).
  Recent/favorite rendering never
  stats a known remote path, and remote package classification uses suffixes instead of NSURL
  resource reads. Stale-folder scans run off-thread, one per tab; discard results after a path
  or filter change. Network tabs poll because native watches can miss changes; no extra synchronous
  watcher or missing-root ancestor probes on them. This does not replace QFileSystemModel's own
  filesystem I/O; a real server disconnect/reconnect remains a separate manual verification.
  Linux uses `/proc/self/mountinfo` (`LinuxMounts.h`) to classify FUSE (including SSHFS/rclone),
  NFS and SMB without probing the share. The same generic-icon/type protection and remote
  polling apply there. Windows treats UNC and mapped remote drives the same way via `GetDriveTypeW`.
  Never use `QStorageInfo` on these mounts in status/sidebar rendering:
  `statfs` can itself wait for Drive's API. Remote available space is omitted. A live KDE hang
  was traced to BrowserIconProvider → KDE KIO MIME sniffing → read() of an uncached Drive PNG;
  the previous non-macOS classifier always returned false, bypassing every remote safeguard.
  Folder-loading spinners use an 18 px painted diameter on all platforms.
- **Recent folder identity:** deduplicate by canonical local path (Unicode normalized; case folded
  on Windows), retaining the newest display spelling. Clean existing state on read and remove by
  either alias. Remote paths use lexical identity without contacting the mount. Same basenames in
  different folders remain distinct.

- **Navigation selection lifetime:** clear both current index and selected ranges before changing
  browser roots, including hidden/recycled column selection models. clearSelection() alone keeps
  a current index in the previous folder; deleting/recreating that folder during a modal dialog
  exposed a QSortFilterProxyModel / QItemSelectionModel parent lookup crash. The widget regression
  checks that no old current index remains when its parent disappears.

- **Mac server trash over SSHFS:** `SshTrash` matches live sshfs argv against active mount roots.
  On macOS it reads `KERN_PROCARGS2`. On Linux it reads `/proc/self/mountinfo` and same-user
  sshfs processes in the current mount namespace, which also handles custom `fsname` values.
  fuse-t/SSHFS mounts without an unambiguous
  connection fail closed; never send them to the client's trash. Revalidate mappings per request.
  A job reuses an SSH/Swift helper per endpoint; fixed Foundation code invokes the Mac server's
  native trash API. JSON lines carry paths, version and request id; user paths never enter a shell
  command. The server needs Swift and the client's existing noninteractive SSH credentials.
  `Step::Trash.to` / undone `Step::Create.from` can hold a versioned opaque receipt, even when the
  server trash is outside the mounted share. Restore through `moveItem`/`SshTrash`, not QFile;
  verify the current mount identity and refuse occupied originals. Failed replay steps stay on
  their original undo/redo stack. Lost responses are ambiguous: no automatic retry or local fallback.
  `GIFILES_TEST_SSH_TRASH_DIR` enables the owned-temp-file integration in unit_fileops (home and
  external-volume mounts). SSHFS/fuse-t/NFS can negatively cache a name removed through the client
  even after a native server restore; the integration waits for that separate cache to expire.
  `GIFILES_TEST_SSH_TRASH_FILE` tests trash, undo and redo with a disposable file prepared directly
  on the server. Windows clients use the existing local trash path.

## Not verified yet

- Windows/Linux by hand on a real desktop (see Status), the Windows preview handlers with Office, Linux
  LibreOffice conversion, a real automatic update end to end on each OS, ejecting drives on Windows/Linux.
- macOS by real input: terminal edge drags, a click into the Quick Look system view then Space,
  menu letters and Cmd+J under the Korean input source, BTT drags after the hit-test fix, Claude Code's faint
  text on the real screen (measured offscreen only).
- **Windows config.toml save (CI):** replacing it failed with `Access is denied` for 35 s straight
  (`selectionMenuKeepsBuiltins`, run 45646099500). `Settings::save` now retries every 200 ms for ~35 s, one
  retry at a time, and on Windows writes into the file when the replace is refused (`fe54725`); CI then
  passed. What held the file (our own QFile without FILE_SHARE_DELETE, or a scanner) was never seen: on a
  Windows machine, reproduce and check with Sysinternals `handle.exe` before changing this again.
- i18n: translations were drafted by agents and need a native read (ja, zh_CN especially); dates use the
  Korean pattern in every language (`util::humanDate`).
