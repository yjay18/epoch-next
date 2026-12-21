# Epoch Next on Linux

Epoch Next builds and runs natively on Linux with Qt 6 (`DBus`, Wayland, and XCB) and the shared `epoch_core` Rust crate. Platform availability and device labels come from `Epoch/Core/src/platform.rs` (`Os::Linux` / `Platform`) and runtime secret-store checks in `UI/Qt/Application.cpp`.

## Mac-only inventory and Linux equivalents

| Piece | Linux behaviour | Files |
| --- | --- | --- |
| Capability policy | `Platform::current()` (or `Platform::linux(keyring)` in tests) disables Voice, Handoff, Companion link, Text Lens OCR, Paper Print, and Sparkle; `command_visible` and feature flags hide unavailable entries uniformly | `Epoch/Core/src/platform.rs`, `Epoch/Core/src/{lib,bar,chat,companion}.rs`, `Epoch/Core/src/bar/tools{,/guide}.rs`, `Epoch/Epoch.{h,cpp}`, `UI/Qt/Application.cpp` |
| Secrets (`Keychain.mm`) | Async FreeDesktop Secret Service client over `Qt6::DBus` (`org.freedesktop.secrets`, matching Mac service labels `"Epoch Next AI"`, `"Epoch Next Safe Storage"`, `"Epoch Next Memories"`, `"Epoch Next Recall"`, `application = "com.yuuv.epochnext"`); activates service if needed, resolves `default` collection alias, unlocks without timeouts while prompts are open, zero plain-file fallback, hides secret-backed features if unavailable | `Epoch/Keychain.{h,mm}`, `Epoch/KeychainLinux.{h,cpp}`, `Epoch/ChatBridge.{h,cpp}`, `Epoch/ChatPage.cpp`, `Epoch/PasswordsPage.cpp`, `Epoch/RecallDialog.cpp`, `Epoch/EpochPage.cpp` |
| Saved password reveal & unlock | Secret Service async store unlock (`unlock_passwords_async`); revealing a saved password runs asynchronously without a system password prompt, keeping user-activation checks and the 30s auto-hide timer; offscreen fixture hooks stay test-only | `Epoch/PasswordsAuth.{h,mm}`, `Epoch/PasswordsAuthLinux.cpp`, `Epoch/PasswordsBridge.{h,cpp}`, `Epoch/Logins.cpp` |
| Chat PDF attachments | Pure-Rust extractor via `lopdf` (`nom_parser`), run in a short-lived child process (`ladybird --epoch-pdf-text`) with 1 GiB data, 15 s CPU and 20 s wall-clock limits, because release builds abort on panic and lopdf inflates streams without a limit (25 MiB cap, 500-page cap, `O_NOFOLLOW`, rejects encrypted/empty/symlink/oversized files); macOS retains PDFKit | `Epoch/Core/src/pdf.rs`, `Epoch/Core/src/lib.rs`, `Epoch/Core/Cargo.toml`, `Cargo.lock`, `Epoch/ChatPdf.{h,cpp,mm}`, `Epoch/ChatBridge.cpp`, `Epoch/Epoch.cpp` |
| Voice, dictation & Read aloud | Hidden everywhere (command bar, tool palette, context menu, Chat UI, settings) because Linux ships no standard on-device speech recognizer; AVFoundation/Speech code and tests stay `APPLE`-only | `Epoch/Voice.h`, `Epoch/VoiceMac.mm`, `Epoch/SpeechBridge.h`, `Epoch/Speech.mm`, `Epoch/BrowserTools.cpp`, `Epoch/Pages/chat.{html,js}`, `Epoch/CMakeLists.txt`, `Epoch/Tests/{TestEpochReading,TestEpochWindow}.cpp` |
| Text Lens OCR | Hidden in command bar (`/ocr`), page context menu, and native tool menu; macOS Vision code and `TestEpochTextLens` stay `APPLE`-only | `Epoch/Inspector/Vision.mm`, `Epoch/Inspector/{Read,Review}.cpp`, `Epoch/Inspector.cpp`, `Epoch/BrowserTools.cpp`, `Epoch/CMakeLists.txt`, `Epoch/Tests/TestEpochWindow.cpp` |
| Paper print sheet | Native print button hidden (`!defined(AK_OS_MACOS)`); **Save PDF** works through Qt; macOS Print sheet and `TestEpochPaper` stay `APPLE`-only | `Epoch/Paper/{Print.mm,Paper.h,Preview.cpp,Document.h}`, `Epoch/CMakeLists.txt`, `Epoch/Tests/{TestEpochWindow.cpp,WindowChecks.h}` |
| Epoch Browser link, hand-off & import | Live Epoch Browser login link, hand-off actions (`/electron`, Peek/link menus), and `electron-link-section` in Settings are hidden (`Handoff.h` inline stubs, `Port.mm` `APPLE`-only); one-time data import keeps its Linux `XDG_CONFIG_HOME` / `~/.config/{Epoch Browser,epoch-browser}` path | `Epoch/Handoff.{h,mm}`, `Epoch/Port.mm`, `Epoch/BrowserTools.cpp`, `Epoch/Peek/Peek.cpp`, `Epoch/Logins.cpp`, `Epoch/Pages/epoch-settings.html`, `Epoch/Core/src/{companion,import}.rs`, `Epoch/CMakeLists.txt`, `Epoch/Tests/{LoginChecks,PasswordsChecks,TestEpochSettingsPage,TestEpochWindow}.cpp` |
| Software updates (Sparkle) | Sparkle framework, `SoftwareUpdaterMac.mm`, and `TestEpoch*` Sparkle RPATH setup are compiled only when `APPLE` | `UI/Qt/CMakeLists.txt`, `Epoch/CMakeLists.txt` |
| Looks clock & wake timer | `timerfd_create(CLOCK_REALTIME)` (`TFD_TIMER_ABSTIME \| TFD_TIMER_CANCEL_ON_SET`) + `org.freedesktop.login1.Manager.PrepareForSleep` over `QDBusConnection::systemBus()`, skipped under `offscreen` | `Epoch/LooksClock.h`, `Epoch/LooksClockLinux.{h,cpp}`, `Epoch/LooksClock.mm`, `Epoch/Looks.cpp` |
| Keyboard shortcuts & copy | `Qt::CTRL` maps to `Ctrl` (Peek uses `Ctrl+Return`); `epoch-bridge.js` exposes `isMac`, `primaryMod` (`Ctrl+`), `hasCommandMod` across all Pages (`metaKey` on Mac, `ctrlKey` on Linux); device/store copy reads `this computer`, `keyring`, `system keyring`, `Ctrl+` | `Epoch/Pages/epoch-bridge.js`, `Epoch/Pages/{dashboard,docs,docs-block-editor,docs-editor-tools,docs-workspace,files,draw,chat,compare}.js`, `Epoch/Pages/{chat,compare,epoch-settings}.html`, `Epoch/Peek/Peek.cpp`, `Epoch/RecallDialog.cpp`, `Epoch/ChatBridge.cpp`, `Epoch/RecentTabs.cpp`, `Epoch/Core/src/{bar/tools/guide,chat}.rs`, `Epoch/Tests/{TestEpochChat,TestEpochDraw,TestEpochNotes,TestEpochSettingsPage,RecentChecks}.cpp` |
| Desktop integration & XDG | Aperture E hicolor PNGs (`16x16`–`512x512`) and scalable SVG under `com.yuuv.epochnext`; `.desktop` file; `EPOCH_DESKTOP_ID` (`com.yuuv.epochnext`) in `Application.cpp` and `ExternalURLHandler.cpp`; `--version` early exit outside `AK_OS_MACOS`; `xdg-settings` default-browser check, `QDesktopServices::openUrl` / `xdg-open`, XDG StandardPaths (`XDG_DATA_HOME`, `XDG_CONFIG_HOME`, `XDG_CACHE_HOME`, never `~/Library`) | `Epoch/Icons/make-icon.py`, `Epoch/Icons/linux/hicolor/**`, `Epoch/Linux/com.yuuv.epochnext.desktop`, `Epoch/Identity.h.in`, `UI/Qt/{Application,ExternalURLHandler,DefaultBrowserLinux,main}.cpp`, `Libraries/LibCore/StandardPaths.cpp` |
| Window chrome, fixed fonts & UI/Qt Mac files | Window decorations fall back to Qt/WM (`use_native_macos_window_controls()` false), `WA_MacAlwaysShowToolWindow` guarded (`Q_OS_MACOS`), monospace falls back to `QFontDatabase::FixedFont`; upstream `UI/Qt` `.mm`/`.swift` files remain `APPLE`-only alongside Linux peers (`DefaultBrowserLinux.cpp`, `SystemAppearance.cpp`, `AccessibilityInterface.cpp`, `WaylandPointerLock.cpp`) | `UI/Qt/{BrowserWindow,TabBar,CMakeLists.txt}`, `Epoch/{FrameTheme,ToolPalette}.cpp`, `Epoch/Captions/Panel.cpp`, `Epoch/LiveTile.cpp`, `Epoch/Paper/Document.h`, `Epoch/Peek/Peek.cpp` |
| CMake & test harness | `DBus` requested on Linux (`LADYBIRD_QT_COMPONENTS`); `Epoch/CMakeLists.txt` compiles Linux files + links `Qt6::DBus` + installs `.desktop` & icons under `ENABLE_INSTALL_FREEDESKTOP_FILES`; enables portable `BUILD_TESTING` targets (`TestEpochLocalTool` on `APPLE OR LINUX`, Mac-only tests kept behind `APPLE`) | `Meta/CMake/check_for_dependencies.cmake`, `Epoch/CMakeLists.txt`, `Epoch/Tests/{TestEpochReading,TestEpochWindow,WindowChecks.h}` |
| Packaging & manual CI | Creates stripped x86_64 `.AppImage` and `.tar.gz` from `Build/release` with `.desktop`, icons, `package-format`, `SOURCE_COMMIT`, and `SHA256SUMS`; manual `workflow_dispatch` CI workflow on `ubuntu-24.04` with `-DLADYBIRD_BUILD_QT=ON` | `Epoch/release-linux.sh`, `.github/workflows/epoch-linux.yml` |

## Runtime expectations on Linux

- **Secret Service**: Storing Chat provider API keys, encrypting saved passwords (`Passwords`), encrypted `Recall` archives, and `Memories` requires a running or D-Bus-activatable `org.freedesktop.secrets` provider (such as `gnome-keyring-daemon`, KWallet with Secret Service enabled, or KeePassXC Secret Service integration). Without Secret Service, those features stay hidden rather than falling back to plain files.
- **Data directories**: Epoch Next uses XDG base directories (`EpochNext` inside `XDG_DATA_HOME`, `XDG_CONFIG_HOME`, `XDG_CACHE_HOME`, and `XDG_RUNTIME_DIR`). Regenerate Linux hicolor icons with `python3 Epoch/Icons/make-icon.py --linux`.

## Building and packaging on Linux

Install your distribution's packages from `Documentation/BuildInstructionsLadybird.md` (Qt 6.10 or newer, so not Ubuntu 24.04's Qt 6.4) and Rust through rustup, then build Epoch Next:

```bash
./Meta/ladybird.py build
```

`ladybird.py` prepares vcpkg and builds the third-party libraries before configuring. A bare `cmake --preset Release` on a fresh clone fails because `Build/vcpkg-*` does not exist yet.

Run `cargo test --manifest-path Cargo.toml -p epoch_core --locked` and the offscreen test suite under disposable XDG directories:

```bash
xdg_root="$(mktemp -d)"
mkdir -p "$xdg_root/data" "$xdg_root/config" "$xdg_root/cache" "$xdg_root/state" "$xdg_root/runtime"
chmod 700 "$xdg_root/runtime"
LADYBIRD_SOURCE_DIR="$PWD" \
QT_QPA_PLATFORM=offscreen \
XDG_DATA_HOME="$xdg_root/data" \
XDG_CONFIG_HOME="$xdg_root/config" \
XDG_CACHE_HOME="$xdg_root/cache" \
XDG_STATE_HOME="$xdg_root/state" \
XDG_RUNTIME_DIR="$xdg_root/runtime" \
ctest --test-dir Build/release -R '^(TestEpoch|TestBrowserUI$|TestLibWebView$)' --output-on-failure
```

The full `TestUIQt` suite includes cases that launch native browser windows.
For the offscreen bookmark checks, run
`QT_QPA_PLATFORM=offscreen Build/release/bin/TestUIQt --suite TestBookmarkStore`.

Package an x86_64 `.AppImage` and `.tar.gz` from a Release build:

```bash
./Epoch/release-linux.sh Build/release
```

Manual GitHub Actions builds run only via `.github/workflows/epoch-linux.yml` (`workflow_dispatch`).

## Linux-only source files

These files are compiled only on Linux and must be verified in a Linux build:

- `Epoch/KeychainLinux.h`
- `Epoch/KeychainLinux.cpp`
- `Epoch/PasswordsAuthLinux.cpp`
- `Epoch/LooksClockLinux.h`
- `Epoch/LooksClockLinux.cpp`
- `Epoch/ChatPdf.cpp` (runs `ladybird --epoch-pdf-text` through `QProcess`; the child side in `UI/Qt/main.cpp` and the Rust extractor are compiled and tested on macOS)
