# Dot

Dot's code inside this Ladybird fork. Logic is Rust; C++ only joins it to Ladybird.

- `Identity.cmake`: name, data folder and app identifier, in one place. Turns off the update check.
- `Resources.cmake`: Dot's packaged pages, scripts and local fonts.
- `Core/`: the Rust crate `dot_core`.
- `Dot.cpp`: the C++ door into `Core/`.
- `DotPage.cpp`: answers `about:dot` in the browser window.
- `Pages/`: Dot's pages (`dot.html`, `newtab.html` with `cars/` and local `fonts/`).
- `Tests/TestDotPage.cpp`: a windowless test of `about:dot`.
- `Tests/TestNewTabPage.cpp`: a windowless test of `about:newtab`.
- `Icons/make-icon.py`: draws the macOS 26 icon mark.

## Hooks in Ladybird's files

Everything else lives here. When a rebase conflicts, re-apply these.

| File | Hook |
| --- | --- |
| `CMakeLists.txt` | `add_subdirectory(Dot)` after `UI` |
| `Cargo.toml` | workspace member `Dot/Core` |
| `Meta/CMake/cmake_options.cmake` | includes `Identity.cmake` last |
| `Libraries/LibWebView/Profile.cpp`, `Application.cpp`, `CrashReportStore.cpp`, `Libraries/LibDevTools/FirefoxClient.cpp`, `Tests/LibWebView/TestProfile.cpp` | data folder from `DOT_DATA_DIRECTORY_NAME` |
| `Libraries/LibWebView/ReportSubmission.cpp` | no report server |
| `UI/Qt/BookmarkStore.cpp` | no default bookmarks |
| `UI/Qt/Application.cpp` | `register_dot_pages()` |
| `UI/cmake/ResourceFiles.cmake` | includes `Dot/Resources.cmake` (replaces `newtab.html`, ships `Pages/dot.html`, `cars/` and `fonts/`) |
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
