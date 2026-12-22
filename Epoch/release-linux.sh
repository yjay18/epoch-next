#!/usr/bin/env bash
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

set -euo pipefail
export LC_ALL=C

cd "$(dirname "${BASH_SOURCE[0]}")/.."

die() {
    printf '%s\n' "$*" >&2
    exit 1
}

if [ "$#" -gt 1 ]; then
    die "Usage: Epoch/release-linux.sh [BUILD_DIR]"
fi

arch="$(uname -m)"
if [ "$arch" != "x86_64" ]; then
    die "Epoch/release-linux.sh packages Linux x86_64 builds (found: $arch)."
fi

build_dir="${1:-Build/release}"
[ -d "$build_dir" ] || die "Missing build directory: $build_dir"
build_dir="$(realpath "$build_dir")"

version="$(sed -n 's/^set(EPOCH_VERSION "\([^"]*\)").*/\1/p' Epoch/Identity.cmake)"
[[ $version =~ ^[0-9]+(\.[0-9]+){2}$ ]] || die "Invalid Epoch Next version in Epoch/Identity.cmake: $version"

[[ -z "$(git status --porcelain --untracked-files=no)" ]] || die "Commit or discard tracked changes before running release-linux.sh."
revision="$(git rev-parse --verify 'HEAD^{commit}')" || die "Cannot determine the Epoch Next release commit."
built_commit="$build_dir/Epoch/SOURCE_COMMIT"
[ -f "$built_commit" ] && [ "$(<"$built_commit")" = "$revision" ] || die "Rebuild Epoch Next from HEAD before packaging."

[ -x "$build_dir/bin/ladybird" ] || die "Missing built binary: $build_dir/bin/ladybird"

LINUXDEPLOY_URL=https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1
LINUXDEPLOY_SHA256=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
APPIMAGETOOL_URL=https://github.com/AppImage/appimagetool/releases/download/1.9.1
APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
RUNTIME_URL=https://github.com/AppImage/type2-runtime/releases/download/20251108
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

mkdir -p Build/dist
work="$(mktemp -d "$PWD/Build/dist/.release-linux.XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT

launch="$work/launch"
mkdir -p "$launch/data" "$launch/config" "$launch/cache" "$launch/runtime"
chmod 700 "$launch/runtime"
reported_version="$(
    env \
        QT_QPA_PLATFORM=offscreen \
        XDG_DATA_HOME="$launch/data" \
        XDG_CONFIG_HOME="$launch/config" \
        XDG_CACHE_HOME="$launch/cache" \
        XDG_RUNTIME_DIR="$launch/runtime" \
        timeout 20 "$build_dir/bin/ladybird" --version 2>/dev/null
)" || die "Failed to query --version from $build_dir/bin/ladybird."
[ "$reported_version" = "Version $version" ] || die "Rebuild Epoch Next before packaging ($reported_version != Version $version)."

fetch() {
    local url="$1" sha256="$2" file="$3"
    curl --fail --location --silent --show-error --retry 5 --output "$work/$file" "$url"
    echo "$sha256  $work/$file" | sha256sum --check --quiet
    chmod +x "$work/$file"
}

fetch "$LINUXDEPLOY_URL/linuxdeploy-x86_64.AppImage" "$LINUXDEPLOY_SHA256" linuxdeploy
fetch "$APPIMAGETOOL_URL/appimagetool-x86_64.AppImage" "$APPIMAGETOOL_SHA256" appimagetool
fetch "$RUNTIME_URL/runtime-x86_64" "$RUNTIME_SHA256" runtime

export APPIMAGE_EXTRACT_AND_RUN=1

appdir="$work/AppDir"
cmake --install "$build_dir" --prefix "$appdir/usr" --component ladybird_Runtime --strip

# Drop any upstream desktop integration files if a previous install populated them.
rm -f \
    "$appdir/usr/share/applications/org.ladybird.Ladybird.desktop" \
    "$appdir/usr/share/dbus-1/services/org.ladybird.Ladybird.service" \
    "$appdir/usr/share/icons/hicolor/scalable/apps/org.ladybird.Ladybird.svg" \
    "$appdir/usr/share/metainfo/org.ladybird.Ladybird.metainfo.xml"

install -Dm644 Epoch/Linux/com.yuuv.epochnext.desktop "$appdir/usr/share/applications/com.yuuv.epochnext.desktop"
mkdir -p "$appdir/usr/share/icons/hicolor"
cp -a Epoch/Icons/linux/hicolor/. "$appdir/usr/share/icons/hicolor/"

out="$work/output"
mkdir -p "$out"

# Build the tarball before linuxdeploy rewrites AppDir RPATHs.
tar_name="Epoch-Next-$version-Linux-x86_64.tar.gz"
tar_stage="$work/tarball"
tar_root="$tar_stage/Epoch-Next-$version-Linux-x86_64"
mkdir -p "$tar_root"
cp -a "$appdir/usr/." "$tar_root/"
mkdir -p "$tar_root/share/Lagom"
printf 'Archive\n' >"$tar_root/share/Lagom/package-format"
printf '%s\n' "$revision" >"$tar_root/SOURCE_COMMIT"
tar -C "$tar_stage" -czf "$out/$tar_name" "Epoch-Next-$version-Linux-x86_64"

mkdir -p "$appdir/usr/share/Lagom"
printf 'AppImage\n' >"$appdir/usr/share/Lagom/package-format"

# linuxdeploy rewrites usr/lib runpaths and can break ICU's data symbol offset; keep a clean copy of libicudata.
mapfile -d '' icu_data_libraries < <(find "$appdir/usr/lib" -maxdepth 1 -type f -name 'libicudata.so.*' -print0)
mkdir -p "$work/icu-data"
for library in "${icu_data_libraries[@]}"; do
    cp -p "$library" "$work/icu-data/"
done

"$work/linuxdeploy" --appdir "$appdir" \
    --deploy-deps-only "$appdir/usr/lib" --deploy-deps-only "$appdir/usr/libexec" \
    --executable "$appdir/usr/bin/ladybird" \
    --desktop-file "$appdir/usr/share/applications/com.yuuv.epochnext.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/scalable/apps/com.yuuv.epochnext.svg"

for library in "${icu_data_libraries[@]}"; do
    cp -p "$work/icu-data/$(basename "$library")" "$library"
done

for dir in "$appdir/usr/lib" "$appdir/usr/Qt6/plugins"; do
    [ -d "$dir" ] || continue
    min_depth=1
    if [ "$dir" = "$appdir/usr/lib" ]; then
        min_depth=2
    fi
    while IFS= read -r library; do
        if patchelf --print-rpath "$library" >/dev/null 2>&1; then
            patchelf --set-rpath "\$ORIGIN:\$ORIGIN/$(realpath --relative-to="$(dirname "$library")" "$appdir/usr/lib")" "$library"
        fi
    done < <(find "$dir" -mindepth "$min_depth" -type f -name '*.so*')
done

ln -sf usr/bin/ladybird "$appdir/AppRun"

appimage_name="Epoch-Next-$version-Linux-x86_64.AppImage"
ARCH=x86_64 "$work/appimagetool" --no-appstream --runtime-file "$work/runtime" \
    "$appdir" "$out/$appimage_name"

printf '%s\n' "$revision" >"$out/SOURCE_COMMIT"
(cd "$out" && sha256sum "$appimage_name" "$tar_name" >SHA256SUMS)

dist="Build/dist/$version"
mkdir -p "$dist"
mv "$out/$appimage_name" "$out/$tar_name" "$out/SOURCE_COMMIT" "$out/SHA256SUMS" "$dist/"
printf 'Linux release files: %s/\n' "$dist"
