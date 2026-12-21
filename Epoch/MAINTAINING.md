# Maintaining Epoch Next

## Weekly upstream sync

Use a clean checkout and a new local branch. Add the remote once if it is missing
with `git remote add upstream https://github.com/LadybirdBrowser/ladybird.git`.
Record the old fork and upstream tips before starting.

```sh
git status --short --branch
git rev-parse refs/heads/epoch
git fetch upstream
git rev-parse upstream/master
git switch -c sync-ladybird refs/heads/epoch
git rebase --no-update-refs upstream/master
```

If you keep a local mirror of upstream, advance it only after confirming that
`git merge-base --is-ancestor refs/heads/master upstream/master` succeeds and
no worktree has it checked out. Use `git branch -f master upstream/master`.
Keep the source branch intact until the integration branch has passed review.

Resolve conflicts against the [hook inventory](README.md#hooks-in-ladybirds-files).
Preserve upstream dependency versions in `Cargo.lock` and reconcile only the fork's
crate entries. Check the Rust and C++ declarations together, including generated
bindings, painting and screenshot IPC. Stage each resolution and use
`git rebase --continue`. If conflicts take two hours, use `git rebase --abort`,
keep the previous base and name it in the release notes.

Check `rg -n Ladybird Base/res/ladybird/about-pages` for newly visible upstream
wording. Preserve upstream credits. Review `git ls-files .github/workflows`
for inherited jobs before sharing any branch. Compare the fork changes and check
the build instructions against the new base.

## Focused checks on macOS

Use a disposable test account with synthetic profiles. From the repository root,
run one step at a time and stop on failure. Use the default release configuration
with Qt, tests and update checks enabled. Confirm each requested suite ran.
The report tests use local fixtures and the login tests substitute a reader.
Keep Qt offscreen so clipboard assertions only see the offscreen plugin’s
in-memory clipboard. Never use a personal profile or actual login data.

```sh
export LADYBIRD_SOURCE_DIR="$PWD" QT_QPA_PLATFORM=offscreen
./Meta/ladybird.py build
cmake --build Build/release --target epoch_core-test
ctest --test-dir Build/release -j 1 --no-tests=error --output-on-failure \
  -R '^TestEpoch(Bar|Frame|SettingsPage|Audio|Peek|Highlights|TextLens|Paper|Logins|TabSelection)$'
ctest --test-dir Build/release -j 1 --no-tests=error --output-on-failure -R '^TestEpochPort$'
Build/release/bin/TestUIQt --suite TestBookmarkStore
for suite in TestProfile TestUpdateCheck TestCrashReportSubmission TestWebCompatReport
do
    Build/release/bin/TestLibWebView --suite "$suite" || break
done
Build/release/bin/test-web --temporary-profile -j 1 --per-test-timeout 120 \
  -f 'Text/input/HTML/HTMLMediaElement-adopted-into-a-popup-plays-audio-for-the-popups-tab.html'
```

Repeat the Peek and popup audio checks, then repeat the latter alongside the
other media fixtures with `-f 'Text/input/HTML/*audio*'`. Check scroll restoration
and make sure audio ownership transfers to the popup while playback continues. Record skips and timeouts.

Keep two tests out of unattended runs. The full `TestUIQt` suite includes
`TestNewPrivateWindow`, which starts browser processes and opens real windows.
Select individual suites as above. `LibWebAccessibilityBridgeMacLayer1` starts the
native browser and drives the macOS accessibility interface. It needs permission
and can affect foreground focus. Never run either in a background verification pass.

For optional frame comparisons, set `EPOCH_FRAME_SHOT_DIR` to an output directory
and `EPOCH_FRAME_REFERENCE_DIR` to a fixture directory containing
`reference-dark.png` and `reference-light.png`.

## Focused checks on Linux

Install the dependencies in the [Linux guide](LINUX.md#building-and-packaging-on-linux).
Build and run the Rust and browser tests with disposable XDG directories.

```sh
./Meta/ladybird.py build
cargo test --manifest-path Cargo.toml -p epoch_core --locked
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

See the Linux guide for the focused offscreen bookmark suite.

## Release review

Keep `EPOCH_VERSION` in [Identity.cmake](Identity.cmake), the [core crate](Core/Cargo.toml)
and its [lock entry](../Cargo.lock) aligned. Add versioned text in `ReleaseNotes/`.
The extractor has its own version. Check the installation instructions and
[third-party notices](../NOTICE) against the staged archive.

Packaging, signing, notarisation, upload and publication require separate maintainer
approval. After approval, package from the reviewed release commit using
`Epoch/release.sh`. Put an OpenSSL executable with Ed25519 support on `PATH`
or supply it through `EPOCH_OPENSSL`. Keep that commit checked out for the
separate `Epoch/release.sh --github-draft` step. This checks the local `SOURCE_COMMIT`
alongside the notarised files before upload. Inspect the draft tag, commit, beta title,
DMG, ZIP, notes, appcast, release index and checksums before publishing.

The [latest release endpoint](https://docs.github.com/en/rest/releases/releases#get-the-latest-release)
excludes drafts and prereleases. Use **beta** in the title and notes. When approved,
publish as the latest regular release for the [download links](https://docs.github.com/en/repositories/releasing-projects-on-github/linking-to-releases)
to work. The index and appcast use those links. Notes and the signed update archive
use a versioned tag. Test the public download and a signed upgrade on a separate
Mac account before announcing. Older builds still point to their original feed.
