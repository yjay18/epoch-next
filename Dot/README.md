# Dot

Dot's code inside this Ladybird fork. Logic is Rust; C++ only joins it to Ladybird.

- `Identity.cmake`: name, data folder and app identifier, in one place. Turns off the update check.
- `Resources.cmake`: Dot's packaged pages, scripts, local fonts, and `bangs.LICENSE`.
- `Core/`: the Rust crate `dot_core` (settings store in `dot-settings.json`, address-bar resolver in `bar.rs` with embedded `bangs.json` and `bangs.LICENSE`, quiet-launch gate, message replies) and `LibDot`.
- `Dot.cpp`: the C++ door into `Core/`.
- `DotPage.cpp`: generic native page for `about:dot` and `about:dot-settings`, plus minimal-start menu trim.
- `Pages/`: Dot's pages (`dot.html`, `dot-settings.html`, `newtab.html` with `cars/` and local `fonts/`, `welcome.html`, `welcome.css`, `welcome.js`).
- `Tests/TestDotBar.cpp`: an offscreen Qt test of address-bar bangs, site keywords, slash commands, and first-row suggestions.
- `Tests/TestDotPage.cpp`: a windowless test of `about:dot`.
- `Tests/TestDotSettingsPage.cpp`: a windowless test of `about:dot-settings` writing `dot-settings.json`.
- `Tests/TestNewTabPage.cpp`: a windowless test of `about:newtab`.
- `Icons/make-icon.py`: draws the macOS 26 icon mark.

## Hooks in Ladybird's files

Everything else lives here. When a rebase conflicts, re-apply these.

| File | Hook |
| --- | --- |
| `CMakeLists.txt` | `add_subdirectory(Dot/Core)` after `AK`, and `add_subdirectory(Dot)` after `UI` |
| `Cargo.toml` | workspace member `Dot/Core` |
| `Meta/CMake/cmake_options.cmake` | includes `Identity.cmake` last |
| `Libraries/LibWebView/CMakeLists.txt` | links `LibDot` |
| `Libraries/LibWebView/Profile.cpp`, `Application.cpp`, `CrashReportStore.cpp`, `Libraries/LibDevTools/FirefoxClient.cpp`, `Tests/LibWebView/TestProfile.cpp` | data folder from `DOT_DATA_DIRECTORY_NAME` |
| `Libraries/LibWebView/Application.h`, `Application.cpp`, `ViewImplementation.cpp` | `Dot::init(...)`, quiet-launch gate on automatic filter-list/update jobs, `did_finish_page_load(...)` release on first http/https load |
| `Libraries/LibWebView/Omnibox.cpp` | `Dot::resolve_bar_input(...)` at the start of `url_for_omnibox_destination(...)` |
| `Libraries/LibWebView/Autocomplete.cpp` | `Dot::resolve_bar_input(...)` in `make_verbatim_autocomplete_suggestion(...)` and skipping remote suggestions for resolved bar inputs |
| `Libraries/LibWebView/Settings.cpp` | `ui.toolbar.show_feedback_button` default from `Dot::show_feedback_button_by_default()` |
| `Libraries/LibWebView/ReportSubmission.cpp` | no report server |
| `UI/Qt/BookmarkStore.cpp` | no default bookmarks |
| `UI/Qt/Application.cpp` | `Dot::init(data_directory)` and `register_dot_pages()` |
| `UI/Qt/ApplicationActions.cpp` | `adjust_dot_help_menu(*m_help_menu)` hides Send Feedback |
| `Base/res/ladybird/about-pages/settings.html` | `Dot` sidebar link opening `about:dot-settings` |
| `UI/cmake/ResourceFiles.cmake` | includes `Dot/Resources.cmake` (replaces `newtab.html` and `welcome.*`, ships `dot.html`, `dot-settings.html`, `cars/` and `fonts/`) |
| `UI/Info.plist` | names follow `LADYBIRD_BROWSER_NAME` |
| `UI/Icons/macos/` | Dot's icon, files replaced |
| `Cargo.lock` | `dot_core` package entry |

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

If `Cargo.lock` conflicts, take `upstream/master`'s copy and let `cargo` re-add `dot_core`. For any other conflict, re-apply the one-line hook listed in the table above.
