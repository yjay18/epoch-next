# Dot

Dot's code inside this Ladybird fork. Logic is Rust; C++ only joins it to Ladybird.

- `Identity.cmake`: name, data folder and app identifier, in one place. Turns off the update check.
- `Core/`: the Rust crate `dot_core`.
- `Dot.cpp`: the C++ door into `Core/`.
- `DotPage.cpp`: answers `about:dot` in the browser window.
- `Pages/`: Dot's pages.
- `Tests/TestDotPage.cpp`: a windowless test of `about:dot`.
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
| `UI/cmake/ResourceFiles.cmake` | ships `Pages/dot.html` |
| `UI/Info.plist` | names follow `LADYBIRD_BROWSER_NAME` |
| `UI/Icons/macos/` | Dot's icon, files replaced |

The built app is still `Build/release/bin/Ladybird.app`; the folder name only matters when it is installed.
