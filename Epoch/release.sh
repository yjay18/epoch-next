#!/bin/zsh
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

set -euo pipefail
export LC_ALL=C
cd "${0:A:h}/.."

die() { print -ru2 -- "$*"; exit 1; }

[[ $# == 0 || ( $# == 1 && $1 == --github-draft ) ]] || die "Usage: Epoch/release.sh [--github-draft]"
identity=${EPOCH_SIGN_IDENTITY:--}
profile=${EPOCH_NOTARY_PROFILE:-}
key=${EPOCH_SPARKLE_KEY:-}
[[ -z $profile || ( $identity != - && -n $key ) ]] || die "A notarized release needs EPOCH_SIGN_IDENTITY and EPOCH_SPARKLE_KEY."
feed=$(sed -n 's/^set(EPOCH_FEED_URL "\(https:\/\/[^"]*\)").*/\1/p' Epoch/Identity.cmake)
[[ $feed == https://github.com/yjay18/epoch-next/releases/latest/download ]] || die "Unexpected Epoch Next feed."
expected_version=$(sed -n 's/^set(EPOCH_VERSION "\([^"]*\)").*/\1/p' Epoch/Identity.cmake)
[[ $expected_version =~ '^[0-9]+(\.[0-9]+){2}$' ]] || die "Invalid Epoch Next version."

# Packaging and upload can happen days apart. Record the reviewed commit locally.
[[ -z $(git status --porcelain --untracked-files=no) ]] || die "Commit or discard tracked changes before running release.sh."
if [[ $# == 1 || -n $profile ]]; then
    revision=$(git rev-parse --verify 'HEAD^{commit}') || die "Cannot determine the Epoch Next release commit."
fi
if [[ $# == 0 && -n $profile ]]; then
    built_commit=Build/release/Epoch/SOURCE_COMMIT
    [[ -f $built_commit && $(<"$built_commit") == "$revision" ]] || die "Rebuild Epoch Next from HEAD before packaging."
fi

# Upload only the verified snapshot from an earlier notarised build. The maintainer publishes it separately.
if [[ $# == 1 ]]; then
    version=$expected_version
    dist=Build/dist/$version name=Epoch-Next-$version
    [[ -f $dist/SOURCE_COMMIT && $(<"$dist/SOURCE_COMMIT") == "$revision" ]] || die "Check out the commit used for packaging before drafting."
    snapshot=$(mktemp -d "$PWD/Build/dist/.draft.XXXXXXXX")
    trap 'rm -rf -- "$snapshot"' EXIT
    assets=("$name.dmg" "$name.zip" "$version.txt" appcast.xml releases.json)
    for file in "${assets[@]}" SHA256SUMS; do
        [[ -f $dist/$file ]] || die "Missing $dist/$file: run Epoch/release.sh first."
        cp "$dist/$file" "$snapshot/$file"
    done
    dist=$snapshot
    (cd "$dist" && shasum -a 256 "${assets[@]}" | cmp - SHA256SUMS) || die "Release files differ from the notarized build."
    xcrun stapler validate "$dist/$name.dmg" || die "Only a notarised release can be uploaded."
    # A GitHub prerelease never becomes the target of releases/latest/download.
    gh release create "v$version" --repo yjay18/epoch-next --draft --target "$revision" \
        --title "Epoch Next $version beta" --notes-file "$dist/$version.txt" \
        "$dist/$name.dmg" "$dist/$name.zip" "$dist/$version.txt" "$dist/appcast.xml" "$dist/releases.json" "$dist/SHA256SUMS"
    exit 0
fi

# macOS's own openssl is LibreSSL, which cannot sign Ed25519 raw input: prefer Homebrew's OpenSSL
openssl=${EPOCH_OPENSSL:-}
if [[ -z $openssl ]]; then
    for o in /opt/homebrew/bin/openssl /usr/local/bin/openssl "$(command -v openssl)"; do [[ -x $o ]] && { openssl=$o; break; }; done
fi
[[ -n $openssl && $("$openssl" version) == "OpenSSL "[3-9]* ]] || die "Install OpenSSL 3 or later, or set EPOCH_OPENSSL."

mkdir -p Build/dist
work=$(mktemp -d "$PWD/Build/dist/.release.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
stage=$work/stage
app="$work/image/Epoch Next.app"
cmake --install Build/release --prefix "$stage" --component ladybird_Runtime
# com.apple.developer.* entitlements (upstream's passkeys one) need a provisioning profile, and Epoch Next has none:
# macOS kills an app that claims one without it. No code uses Apple's browser passkey API yet.
python3 -c 'import plistlib, sys
for path in sys.argv[1:]:
    with open(path, "rb") as f: entitlements = plistlib.load(f)
    with open(path, "wb") as f: plistlib.dump({k: v for k, v in entitlements.items() if not k.startswith("com.apple.developer.")}, f)' "$stage"/entitlements/*.release.entitlements
# The install copies lib/*.dylib into the bundle before it installs Ladybird's own shared libraries (upstream ships
# static ones), so copy them in now.
cp -a "$stage"/lib/*.dylib "$stage/bundle/Ladybird.app/Contents/lib/"
mkdir -p "$work/image"
ditto "$stage/bundle/Ladybird.app" "$app"
plist="$app/Contents/Info.plist"
plist_value() { /usr/libexec/PlistBuddy -c "Print :$1" "$plist"; }
version=$(plist_value CFBundleShortVersionString)
[[ $version == "$expected_version" ]] || die "Rebuild Epoch Next before packaging a new version."
[[ $(plist_value SUFeedURL) == "$feed/appcast.xml" ]] || die "The bundle has the wrong update feed."
minimum=$(plist_value LSMinimumSystemVersion)
main=$(plist_value CFBundleExecutable)
[[ $version =~ '^[0-9]+(\.[0-9]+)+$' ]] || die "Invalid bundle version: $version"
[[ $minimum =~ '^[0-9]+(\.[0-9]+)+$' ]] || die "Invalid minimum macOS version: $minimum"
name=Epoch-Next-$version
out=$work/output
mkdir -p "$out"

# Inspect all slices and retain the file list for signing after stripping.
find "$app" -type f -print0 > "$work/files"
machos=()
while IFS= read -r -d '' binary; do
    description=$(file -b "$binary")
    [[ $description == Mach-O* ]] || continue
    machos+=("$binary")
    otool -arch all -L "$binary" > "$work/links"
    otool -arch all -l "$binary" > "$work/commands"
    load_paths=$(awk '
        FNR == NR && /^[[:space:]]/ {
            sub(/^[[:space:]]+/, ""); sub(/ \(compatibility version .*$/, ""); print
        }
        FNR != NR && $1 == "cmd" { rpath = ($2 == "LC_RPATH") }
        FNR != NR && rpath && $1 == "path" {
            sub(/^[[:space:]]*path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print
        }
    ' "$work/links" "$work/commands")
    for load_path in "${(@f)load_paths}"; do
        case $load_path in
            ""|@executable_path|@executable_path/*|@loader_path|@loader_path/*|@rpath/*|/usr/lib|/usr/lib/*|/System|/System/*) ;;
            *) die "External load path in $binary: $load_path" ;;
        esac
    done
    strip -S "$binary"
    # Error messages name source files by full path. Blank out the builder's home folder without moving any byte.
    perl -0777 -pi -e 's{\Q$ENV{HOME}\E}{"/build" . "/" x (length($ENV{HOME}) - 6)}ge' "$binary"
done < "$work/files"
print "Checked and stripped ${#machos} Mach-O files."
home_files=$(find "$app" -type f -exec sh -c 'grep -alF "$HOME" "$@" || [ "$?" -eq 1 ]' sh {} +)
[[ -z $home_files ]] || die "The app still names the builder's home folder: $home_files"

# A dry run signs ad hoc, without a Team ID, and the hardened runtime then refuses every library, so it leaves the
# runtime off to keep the dry-run app launchable.
timestamp=--timestamp runtime=(-o runtime)
[[ $identity != - ]] || timestamp=--timestamp=none runtime=()
sign() { codesign --force --sign "$identity" "$timestamp" "${runtime[@]}" "$@"; }

sparkle="$app/Contents/Frameworks/Sparkle.framework"
for binary in "${machos[@]}"; do
    case $binary in
        "$sparkle"/*|"$app/Contents/MacOS/$main") ;;
        "$app/Contents/MacOS/"*)
            sign --entitlements "$stage/entitlements/${binary:t}.release.entitlements" "$binary" ;;
        *) sign "$binary" ;;
    esac
done
sparkle_version="$sparkle/Versions/B"
# Sparkle builds can omit the optional XPC services.
installer="$sparkle_version/XPCServices/Installer.xpc"
downloader="$sparkle_version/XPCServices/Downloader.xpc"
if [[ -d $installer ]]; then
    sign "$installer"
fi
if [[ -d $downloader ]]; then
    sign --preserve-metadata=entitlements "$downloader"
fi
sign "$sparkle_version/Autoupdate"
sign "$sparkle_version/Updater.app"
sign "$sparkle"
sign --entitlements "$stage/entitlements/ladybird.release.entitlements" "$app"
codesign --verify --strict --deep "$app"
# codesign, notarization and Gatekeeper all accept entitlements that macOS refuses at launch, so start the signed app
# once. --version answers before Qt starts, and the scratch folders keep it away from real profiles.
mkdir "$work/launch"
[[ $(env XDG_DATA_HOME="$work/launch" XDG_CONFIG_HOME="$work/launch" XDG_CACHE_HOME="$work/launch" XDG_RUNTIME_DIR="$work/launch" \
    perl -e 'alarm 20; exec @ARGV' "$app/Contents/MacOS/$main" --version 2> /dev/null) == "Version $version" ]] \
    || die "macOS refused to start the signed app."

notarize() {
    xcrun notarytool submit "$1" --keychain-profile "$profile" --wait --output-format json > "$work/notary.json"
    python3 -c 'import json, sys; result = json.load(sys.stdin); sys.exit(0 if result["status"] == "Accepted" else str(result))' < "$work/notary.json"
    xcrun stapler staple "$2"
}
if [[ -n $profile ]]; then
    ditto -c -k --keepParent "$app" "$work/notary.zip"
    notarize "$work/notary.zip" "$app"
    spctl --assess --type execute -vv "$app"
fi

ln -s /Applications "$work/image/Applications"
hdiutil create -volname 'Epoch Next' -srcfolder "$work/image" -format UDZO "$out/$name.dmg"
codesign --sign "$identity" "$timestamp" "$out/$name.dmg"
if [[ -n $profile ]]; then
    notarize "$out/$name.dmg" "$out/$name.dmg"
    spctl --assess --type open --context context:primary-signature -vv "$out/$name.dmg"
fi

ditto -c -k --sequesterRsrc --keepParent "$app" "$out/$name.zip"
if [[ -z $key ]]; then
    key=$work/sparkle.pem
    (umask 077; "$openssl" genpkey -algorithm ed25519 -out "$key")
fi
"$openssl" pkey -in "$key" -pubout -out "$work/sparkle-public.pem"
if [[ -n ${EPOCH_SPARKLE_KEY:-} ]]; then
    public_key=$("$openssl" pkey -pubin -in "$work/sparkle-public.pem" -outform DER |
        tail -c 32 | "$openssl" base64 -A)
    [[ $public_key == "$(plist_value SUPublicEDKey)" ]] || die "Sparkle key does not match the bundle."
fi
export RELEASE_OPENSSL="$openssl"
python3 - "$out" "$feed" "$version" "$minimum" "$key" "$work" <<'PY'
import base64
from datetime import datetime, timezone
from email.utils import format_datetime
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

out, feed, version, minimum, key, work = sys.argv[1:]
out, work = Path(out), Path(work)
name = f"Epoch-Next-{version}"
archive = out / f"{name}.zip"
assets = f"{feed.removesuffix('/latest/download')}/download/v{version}"
now = datetime.now(timezone.utc).replace(microsecond=0)
openssl = os.environ["RELEASE_OPENSSL"]

def sign(path):
    raw = subprocess.check_output([openssl, "pkeyutl", "-sign", "-rawin", "-inkey", key, "-in", path])
    return base64.b64encode(raw).decode("ascii")

def verify(path, signature):
    sig_file = work / "signature"
    sig_file.write_bytes(base64.b64decode(signature, validate=True))
    subprocess.run([openssl, "pkeyutl", "-verify", "-rawin", "-pubin",
                    "-inkey", work / "sparkle-public.pem", "-in", path, "-sigfile", sig_file], check=True)

namespace = "http://www.andymatuschak.org/xml-namespaces/sparkle"
ET.register_namespace("sparkle", namespace)
rss = ET.Element("rss", version="2.0")
channel = ET.SubElement(rss, "channel")
ET.SubElement(channel, "title").text = "Epoch Next"
ET.SubElement(channel, "link").text = f"{feed}/appcast.xml"
ET.SubElement(channel, "description").text = "Epoch Next updates"
item = ET.SubElement(channel, "item")
ET.SubElement(item, "title").text = f"Epoch Next {version} beta"
ET.SubElement(item, "pubDate").text = format_datetime(now, usegmt=True)
for tag, value in (("version", version), ("shortVersionString", version), ("minimumSystemVersion", minimum)):
    ET.SubElement(item, f"{{{namespace}}}{tag}").text = value
ET.SubElement(item, "enclosure", {
    "url": f"{assets}/{archive.name}",
    f"{{{namespace}}}edSignature": sign(archive),
    "length": str(archive.stat().st_size),
    "type": "application/octet-stream",
})

payload = work / "appcast-payload.xml"
payload.write_bytes(ET.tostring(rss, encoding="utf-8", xml_declaration=True) + b"\n")
body = payload.read_bytes()
appcast = out / "appcast.xml"
marker = b"<!-- sparkle-signatures:\n"
appcast.write_bytes(body + marker + f"edSignature: {sign(payload)}\nlength: {len(body)}\n-->\n".encode("ascii"))

body, block = appcast.read_bytes().rsplit(marker, 1)
signature, length, end = block.decode("ascii").splitlines()
if length != f"length: {len(body)}" or end != "-->":
    raise ValueError("Invalid appcast signature block")
payload.write_bytes(body)
verify(payload, signature.removeprefix("edSignature: "))
enclosure = ET.fromstring(body).find("./channel/item/enclosure")
verify(archive, enclosure.attrib[f"{{{namespace}}}edSignature"])

notes = f"{version}.txt"
source = Path(os.environ.get("EPOCH_RELEASE_NOTES") or f"Epoch/ReleaseNotes/{notes}")
if not source.read_text(encoding="utf-8").strip():
    raise ValueError("Empty release notes")
shutil.copyfile(source, out / notes)
release = {
    "version": version,
    "published": now.isoformat().replace("+00:00", "Z"),
    "release_notes": f"{assets}/{notes}",
    "downloads": [{
        "platform": "macOS", "architecture": "arm64",
        "name": f"{name}.dmg", "minimum_macos_version": minimum,
    }],
}
manifest = out / "releases.json"
manifest.write_text(json.dumps({"format": 1, "releases": [release]}, indent=2) + "\n", encoding="utf-8")
saved = json.loads(manifest.read_text())
assert saved["format"] == 1 and len(saved["releases"]) == 1
entry, = saved["releases"]
download, = entry["downloads"]
assert {"version", "published", "release_notes"} <= entry.keys()
assert download == {"platform": "macOS", "architecture": "arm64",
                    "name": f"{name}.dmg", "minimum_macos_version": minimum}
print("Verified archive and appcast signatures and releases.json.")
PY

if [[ -n $profile ]]; then
    (cd "$out" && shasum -a 256 "$name.dmg" "$name.zip" "$version.txt" appcast.xml releases.json > SHA256SUMS)
fi
dist="Build/dist/$version"
mkdir -p "$dist"
mv "$out/$version.txt" "$dist/"
mv "$out/$name.dmg" "$out/$name.zip" "$out/appcast.xml" "$out/releases.json" "$dist/"
if [[ -n $profile ]]; then
    mv "$out/SHA256SUMS" "$dist/"
    print -r -- "$revision" > "$dist/SOURCE_COMMIT"
fi
print "Release files: $dist/"
