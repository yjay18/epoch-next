# Epoch Next

Epoch Next is an independent fork of [Ladybird](https://github.com/LadybirdBrowser/ladybird).
It uses Ladybird’s engine and Qt interface. The fork adds a command palette, custom Home
pages, Spaces, split tabs, link previews, local Notes and drawings, a media visualiser
and optional chat with a provider you choose. Press **Command-K** or enter `/guide` to explore.

**0.3.0 beta · Apple silicon Mac · macOS 14.4 or later.** There is no Windows or Intel
build of this beta. Expect broken sites and occasional crashes. Keep another browser and
back up important work. Extensions and protected streaming are unsupported. Epoch Next
has no password saving of its own. Filling from Epoch Browser is off by default. Ad
blocking starts off and can be enabled in Welcome or Settings.

## Install

1. Download the Epoch Next DMG and `SHA256SUMS` from [this fork’s releases](https://github.com/yjay18/epoch-next/releases) when available.
2. Compare `shasum -a 256 Epoch-Next-0.3.0.dmg` with the matching entry. Open the disk
   image and drag **Epoch Next** into Applications.
3. Open Epoch Next and review search suggestions, blocking and updates in Welcome.
   If macOS refuses to open it, stop and [report the problem](https://github.com/yjay18/epoch-next/issues).

If you used Dot Next, quit it before opening Epoch Next for the first time.
Epoch Next copies your profiles and preferences, and macOS may ask for access
to your existing Keychain items. Your original installation stays intact.

Earlier builds use a different update feed. Back up your profile before installing the
beta manually. Avoid opening a newer profile in an older build. See [privacy and limits](PRIVACY.md)
for storage, network requests and recovery.

## Build and test

Start with Xcode 26 or newer, Rust and the [macOS build dependencies](Documentation/BuildInstructionsLadybird.md#macos).
From a fresh checkout, build once and run the Rust tests and two offscreen Qt suites in order.

```sh
git clone https://github.com/yjay18/epoch-next.git
cd epoch-next
CARGO_BUILD_JOBS=3 ./Meta/ladybird.py build -j 6
cmake --build Build/release --target epoch_core-test
QT_QPA_PLATFORM=offscreen ctest --test-dir Build/release -j 1 -R '^(TestEpochBar|TestEpochFrame)$' --output-on-failure
```

[Epoch Next’s source guide](Epoch/README.md) maps the Rust core, native integration and bundled
pages. The [process architecture](Documentation/ProcessArchitecture.md) describes the
engine. See [maintainer checks](Epoch/MAINTAINING.md) before running broader suites.

## Support and credits

Use [Epoch Next issues](https://github.com/yjay18/epoch-next/issues) for reproducible bugs
and the [private reporting route](SECURITY.md) for sensitive issues.
See [contributing](CONTRIBUTING.md) for the review process.

Credit for the engine and browser foundation goes to the [Ladybird project](https://ladybird.org)
and its contributors. This fork has its own releases and support.
See the [BSD 2-Clause licence](LICENSE) and [third-party notices](NOTICE).
