# Dot

Dot's code inside this Ladybird fork. Logic is Rust; C++ only joins it to Ladybird.

- `Identity.cmake`: name, data folder and app identifier, in one place. Turns off the update check.
- `Resources.cmake`: Dot's packaged pages, scripts, WebGL2 home designs (`themes/`), local fonts, and `bangs.LICENSE`.
- `Core/`: the Rust crate `dot_core` (atomic storage service in `storage.rs` with owner-only permissions, fsync, `.bad` quarantine and rolling backups; settings store in `dot-settings.json` including `home`, Notes store in `notes.rs` under profile `docs/` and image container filtering in `notes_image.rs`, address-bar resolver in `bar.rs` with embedded `bangs.json` and `bangs.LICENSE`, quiet-launch gate, home URL helpers, message dispatcher and Rust-to-page event emitter) and `LibDot`.
- `Dot.cpp`: the C++ door into `Core/`, generic `dot:call`/`dot:reply` message dispatcher, and open-page `dot:event` broadcaster.
- `DotPage.cpp`: generic native page for `about:dot`, `about:dot-settings` and `about:notes` wired to the bridge dispatcher and event broadcaster, new-tab URL syncing for Dot's Home setting, the Notes Markdown export picker, plus minimal-start menu trim. `Dot::dispatch_page_message` takes a path picker so headless tests can export into scratch storage.
- `BrandColors.h`, `FrameTheme.h`, `FrameTheme.cpp`: Dot's dark/light frame palettes, default orange accent, compact bar metrics, bundled font loader (`Geist`, `Geist Mono`, `Doto`), active-tab accent painter, and appended Qt chrome stylesheets.
- `FrameIcons.h`, `FrameIcons.cpp`: Dot's dotted-sphere logomark.
- `Pages/`: Dot's pages and styles (`ladybird.css`, `dot-bridge.js` generic `window.dot` RPC/event adapter over `ladybird.sendMessage`, `dot.html`, `dot-settings.html`, `newtab.html` scene dispatcher defaulting bare `about:newtab` to Nebula with `about:newtab?design=road` for the road and `about:newtab?design=<id>` for other designs, `road.css`, `road.js`, `cars/`, `themes/`, and local `fonts/`, `welcome.html`, `welcome.css`, `welcome.js`).
- `Tests/TestDotBar.cpp`: an offscreen Qt test of address-bar bangs, site keywords, slash commands, and first-row suggestions.
- `Tests/TestDotBridge.cpp`: a windowless test of `dot-bridge.js`, `Dot::dispatch_page_message`, unknown-method error replies, Rust-pushed event broadcast/unsubscribe across multiple open Dot pages, and atomic storage persistence with rolling backups across a fresh store.
- `Tests/TestDotFrame.cpp`: an offscreen Qt regression test (and dark/light screenshot generator) for Dot's frame palette, accent, bundled fonts, compact bar geometry, and branding.
- `Pages/notes.html`, `notes-bridge.js`, `notes-theme.css`, `docs*`, `motion.*` and `chat-markdown.*`: the Notes workspace, reached via `/notes`, with the scoped bridge, native clipboard copy, pins, tags, wiki links, backlinks, Trash, templates, find and replace, focus mode, Markdown export and pasted or dropped images. The Electron page helpers live in `notes-organise.*`, `notes-syntax.js` and `docs-editor-tools.js`.
- `Pages/draw.html`, `draw-bridge.js`, `draw-core.js`, `draw.js`, `draw.css` and `panel-presets.js` provide the shared canvas at `about:draw`, reached with `/draw`. `Core/src/drawings.rs` stores scenes and the library under profile `docs/drawings/`. Drawings share Notes' image store, file picker and change events. The Qt page adapter writes text and PNG to the clipboard.
- `Tests/TestDotDraw.cpp` exercises the canvas and file export in the windowless harness. Set `DOT_DRAW_SCREENSHOT_DIR` to capture the test states.
- `Tests/TestDotNotes.cpp`: windowless autosave, conflict recovery, reload, change events, organisation controls, Markdown export and image paste, with optional dark/light screenshots.
- `Tests/TestDotPage.cpp`: a windowless test of `about:dot`.
- `Tests/TestDotSettingsPage.cpp`: a windowless test of `about:dot-settings` writing `dot-settings.json` and previewing and repeating an Electron import.
- `Tests/TestHomeDesigns.cpp`: a windowless test of bare `about:newtab` (Nebula default) and `about:newtab?design=<id>` mounting designs without loading road code, home URL classification, and releasing the WebGL2 renderer when hidden.
- `Tests/TestNewTabPage.cpp`: a windowless test of `about:newtab?design=road`.
- `Icons/make-icon.py`, `Icons/app-browser.png`: Dot's macOS 26 icon mark and 48x48 favicon mark.

## Hooks in Ladybird's files

Everything else lives here. When a rebase conflicts, re-apply these.

| File | Hook |
| --- | --- |
| `CMakeLists.txt` | `add_subdirectory(Dot/Core)` after `AK`, and `add_subdirectory(Dot)` after `UI` |
| `Cargo.toml` | workspace member `Dot/Core` |
| `Meta/CMake/cmake_options.cmake` | includes `Identity.cmake` last |
| `Libraries/LibWebView/CMakeLists.txt` | links `LibDot` |
| `Libraries/LibWebView/HistoryStore.h`, `HistoryStore.cpp` | optional initial visit count for an aggregate Electron history entry (18 added, 10 removed) |
| `Libraries/LibWebView/Profile.cpp`, `Application.cpp`, `CrashReportStore.cpp`, `Libraries/LibDevTools/FirefoxClient.cpp`, `Tests/LibWebView/TestProfile.cpp` | data folder from `DOT_DATA_DIRECTORY_NAME` |
| `Tests/LibWebView/test-webdriver-default-browser.py` | expected strings name Dot Next |
| `Libraries/LibWebView/Application.h`, `Application.cpp`, `ViewImplementation.cpp` | `Dot::init(...)`, startup `Dot::synced_new_tab_url(...)`, quiet-launch gate on automatic filter-list/update jobs, `did_finish_page_load(...)` release on first http/https load |
| `Libraries/LibWebView/Omnibox.cpp` | `Dot::resolve_bar_input(...)` at the start of `url_for_omnibox_destination(...)` |
| `Libraries/LibWebView/Autocomplete.cpp` | `Dot::resolve_bar_input(...)` in `make_verbatim_autocomplete_suggestion(...)` and skipping remote suggestions for resolved bar inputs |
| `Libraries/LibWebView/Settings.cpp` | `ui.toolbar.show_feedback_button` default from `Dot::show_feedback_button_by_default()` |
| `Libraries/LibWebView/ReportSubmission.cpp` | no report server |
| `UI/Qt/BookmarkStore.cpp` | no default bookmarks |
| `UI/Qt/Application.cpp` | `Dot::init(data_directory)`, `register_dot_pages()`, and `QCoreApplication::setApplicationName(BROWSER_NAME)` |
| `UI/Qt/ApplicationActions.cpp` | `adjust_dot_help_menu(*m_help_menu)` hides Send Feedback |
| `UI/Qt/BrandColors.h` | redirects to `Dot/BrandColors.h` |
| `UI/Qt/Theme.cpp` | default light/dark palettes from `Dot/FrameTheme.h` and default orange accent/logomark when `ColorTheme::Neutral` |
| `UI/Qt/ChromeStyle.h`, `ChromeStyle.cpp` | compact radii, `Dot::active_tab_surface`, `Dot::title_font`, `Dot::install_frame_fonts`, and appended Dot QSS stylesheets |
| `UI/Qt/ChromeLayout.h`, `WindowToolbar.cpp` | compact bar height, margins, and button size from `Dot::FrameMetrics` |
| `UI/Qt/Icon.cpp` | `Dot::paint_logomark` |
| `UI/Qt/TabBar.cpp` | compact strip height, tab max width, flat-bottom active tab path, and `Dot::paint_active_tab_accent` |
| `UI/Qt/LocationEdit.cpp` | `Dot::apply_location_edit_font(*this)` applies bundled `Geist Mono`, and `Dot::is_home_url(...)` keeps the bar empty on Dot home design URLs |
| `UI/Qt/SessionStore.cpp` | `Dot::is_home_url(...)` treats Dot home design URLs as new tabs |
| `Base/res/ladybird/about-pages/settings.html` | `Dot` sidebar link opening `about:dot-settings` |
| `Base/res/ladybird/about-pages/settings.html`, `settings/startup.js`, `settings/privacy.js`, `settings/services.js`, `downloads.html`, `version.html` (also Dot's dotted mark: one `d` line, coloured and filled by Dot's `ladybird.css`), `crashes.html`, `certificate.html`, `Libraries/LibWebView/WebUI/SettingsUI.cpp` | user-visible "Ladybird" wording replaced with "Dot Next" (C++ uses `BROWSER_NAME`) |
| `UI/cmake/ResourceFiles.cmake` | includes `Dot/Resources.cmake` (replaces `app-browser.png`, `ladybird.css`, `newtab.html` and `welcome.*`, ships `notes.html`, `draw.html` and their dependencies, `dot.html`, `dot-bridge.js`, `dot-settings.html`, `road.css`, `road.js`, `cars/`, `themes/` and `fonts/`) |
| `UI/Info.plist` | names follow `LADYBIRD_BROWSER_NAME` |
| `UI/Icons/macos/`, `UI/Icons/ladybird.png`, `UI/Icons/ladybird-private.png` | Dot's icon, files replaced |
| `Cargo.lock` | `dot_core` package entry, including locked `base64` and `libc` dependencies |

The built app is still `Build/release/bin/Ladybird.app`; the folder name only matters when it is installed.

## Weekly upstream sync

```sh
git fetch upstream
git branch -f master upstream/master
git checkout dot
git rebase upstream/master
PATH="/opt/homebrew/bin:$HOME/.cargo/bin:$PATH" CARGO_BUILD_JOBS=3 nice -n 10 ./Meta/ladybird.py build -j 6
PATH="/opt/homebrew/bin:$HOME/.cargo/bin:$PATH" nice -n 10 ./Meta/ladybird.py test -j 4
```

If `Cargo.lock` conflicts, take `upstream/master`'s copy and let `cargo` re-add `dot_core`. For any other conflict, re-apply the one-line hook listed in the table above. After a rebase, run `grep -rn "Ladybird" Base/res/ladybird/about-pages` for new user-visible wording.
