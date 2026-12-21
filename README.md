# Epoch Next

Epoch Next is an independent fork of [Ladybird](https://github.com/LadybirdBrowser/ladybird).
It uses Ladybird’s engine and Qt interface. It adds a command palette, custom Home
pages, Spaces, split tabs, link previews, vertical tabs with a floating tab picker,
a media visualiser, local Notes and Draw, and an encrypted password vault.
Optional Chat offers a model picker, side panel, attachments, image generation,
agent mode, Restyle and voice on macOS. Press **Command-K** or **Control-K**, or
enter `/guide` to explore.

**0.3.0 beta**

- **macOS:** Apple silicon, macOS 14.4 or later.
- **Linux:** x86_64, Qt 6.10 or later, build from source. Testing on a real Linux
  machine is pending. AppImage and tarball downloads are planned for a Linux
  release. See the [Linux guide](Epoch/LINUX.md).

Expect broken sites and occasional crashes. Keep another browser and back up
important work. Extensions and protected streaming are unsupported. Saved passwords
stay in a local encrypted vault. The key stays in the macOS Keychain or Linux
Secret Service. Filling from Epoch Browser is off by default. Ad blocking starts
off and can be enabled in Welcome or Settings.

## Install

1. Download the Epoch Next DMG and `SHA256SUMS` from [this fork’s releases](https://github.com/yjay18/epoch-next/releases) when available.
2. Compare `shasum -a 256 Epoch-Next-0.3.0.dmg` with the matching entry. Open the disk
   image and drag **Epoch Next** into Applications.
3. Open Epoch Next and review search suggestions, blocking and updates in Welcome.
   If macOS refuses to open it, stop and [report the problem](https://github.com/yjay18/epoch-next/issues).

Epoch Next was formerly called Dot Next.

Earlier builds use a different update feed. Back up your profile before installing the
beta manually. Avoid opening a newer profile in an older build. See [privacy and limits](PRIVACY.md)
for storage, network requests and recovery.

## Build and test

For Linux, follow the [build and test instructions](Epoch/LINUX.md#building-and-packaging-on-linux).

Start with Xcode 26 or newer, Rust and the [macOS build dependencies](Documentation/BuildInstructionsLadybird.md#macos).
From a fresh checkout, build once and run the Rust tests and two offscreen Qt suites in order.

```sh
git clone https://github.com/yjay18/epoch-next.git
cd epoch-next
./Meta/ladybird.py build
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
and its contributors. Epoch Next is not affiliated with or endorsed by the Ladybird project.
See the [BSD 2-Clause licence](LICENSE) and [third-party notices](NOTICE).
