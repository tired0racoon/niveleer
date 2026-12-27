#!/usr/bin/env bash
# Builds the macOS release package from build/macos-release:
#   dist/Niveleer-<version>-macos-arm64.dmg   Niveleer.app with every library inside
# The app is signed ad hoc (no Apple Developer ID): on first start macOS asks to
# confirm it (right-click > Open, or System Settings > Privacy & Security > Open Anyway).
# Usage: scripts/package-macos.sh [--skip-build]
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/macos-release"
cd "$root"

if [ "${1:-}" != "--skip-build" ]; then
  cmake --preset macos-release
  cmake --build --preset macos-release
fi

version=$(sed -nE 's/^project\(Niveleer VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
stage="$build/stage"
dist="$build/dist"
rm -rf "$stage" "$dist"
mkdir -p "$dist"
cmake --install "$build" --prefix "$stage" --component app

app="$stage/Niveleer.app"
macos="$app/Contents/MacOS"
frameworks="$app/Contents/Frameworks"

# Icon: an .icns made from the brand PNGs.
iconset="$build/niveleer.iconset"
rm -rf "$iconset"
mkdir -p "$iconset" "$app/Contents/Resources"
for s in 16 32 128 256 512; do
  sips -z $s $s app/resources/niveleer-512.png --out "$iconset/icon_${s}x${s}.png" >/dev/null
  d=$((s * 2))
  sips -z $d $d app/resources/niveleer-512.png --out "$iconset/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$app/Contents/Resources/niveleer.icns"

# Libraries that only the Qt plugins load are not in the install set: copy every
# @rpath library that is still missing from vcpkg, until nothing is.
vcpkg_lib="$build/vcpkg_installed/arm64-osx-dynamic-release/lib"
for round in 1 2 3 4 5; do
  missing=$(for f in "$macos"/Niveleer "$macos"/niveleer-cli "$macos"/platforms/*.dylib "$macos"/styles/*.dylib \
                     "$frameworks"/*.dylib; do
              [ -f "$f" ] && otool -L "$f" | awk 'NR>1 && $1 ~ /^@rpath\// {sub("@rpath/","",$1); print $1}'
            done | sort -u | while read -r name; do [ -e "$frameworks/$name" ] || echo "$name"; done || true)
  [ -z "$missing" ] && break
  for name in $missing; do
    if [ -e "$vcpkg_lib/$name" ]; then
      echo "bundling $name"
      cp -a "$vcpkg_lib/$name" "$frameworks/"
      real=$(cd "$vcpkg_lib" && realpath "$name")
      [ -e "$frameworks/$(basename "$real")" ] || cp -a "$real" "$frameworks/"
    fi
  done
done

# Qt's plugins come with RPATHs into the vcpkg tree; let them find Frameworks/.
for f in "$macos"/platforms/*.dylib "$macos"/styles/*.dylib; do
  [ -f "$f" ] || continue
  install_name_tool -add_rpath "@loader_path/../../Frameworks" "$f" 2>/dev/null || true
done
# Every bundled library finds its neighbours.
for f in "$frameworks"/*.dylib; do
  [ -f "$f" ] && [ ! -L "$f" ] || continue
  install_name_tool -add_rpath "@loader_path" "$f" 2>/dev/null || true
done

# Changing load commands breaks signatures: sign everything again, ad hoc.
find "$app" -type f \( -name "*.dylib" -o -perm -u+x \) -print0 | while IFS= read -r -d '' f; do
  codesign --force --sign - --timestamp=none "$f" 2>/dev/null || true
done
codesign --force --deep --sign - --timestamp=none "$app"
codesign --verify --deep --strict "$app"

# The disk image: the app and a link to /Applications.
dmgroot="$build/dmg"
rm -rf "$dmgroot"
mkdir -p "$dmgroot"
cp -R "$app" "$dmgroot/"
ln -s /Applications "$dmgroot/Applications"
cp "$stage/Niveleer.app/Contents/Resources/licenses/Niveleer-LICENSE.txt" "$dmgroot/LICENSE.txt"
hdiutil create -volname "Niveleer $version" -srcfolder "$dmgroot" -ov -format UDZO \
  "$dist/Niveleer-$version-macos-arm64.dmg"

ls -l "$dist"
