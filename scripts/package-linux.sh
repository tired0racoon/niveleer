#!/usr/bin/env bash
# Builds the Linux release packages from build/linux-release:
#   dist/niveleer_<version>_amd64.deb         installs to /opt/niveleer, menu entry, `niveleer` command
#   dist/Niveleer-<version>-x86_64.AppImage   one file, runs without installing
#   dist/Niveleer-<version>-linux-x64.tar.gz  the portable folder
# Needs: dpkg-deb, patchelf, and for the AppImage appimagetool (APPIMAGETOOL=<path>,
# downloaded when missing). Usage: scripts/package-linux.sh [--skip-build]
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/linux-release"
cd "$root"

if [ "${1:-}" != "--skip-build" ]; then
  cmake --preset linux-release
  cmake --build --preset linux-release
fi

version=$(sed -nE 's/^project\(Niveleer VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
stage="$build/stage"
dist="$build/dist"
rm -rf "$stage" "$dist"
mkdir -p "$dist"
cmake --install "$build" --prefix "$stage" --component app

# Libraries that only the Qt plugins load (libQt6XcbQpa, ...) are not in the
# install set: copy whatever is still missing from vcpkg, until nothing is.
vcpkg_lib="$build/vcpkg_installed/x64-linux-dynamic-release/lib"
for round in 1 2 3 4 5; do
  missing=$(for f in "$stage"/niveleer "$stage"/niveleer-cli "$stage"/platforms/*.so "$stage"/styles/*.so \
                     "$stage"/plugins/*.so "$stage"/lib/*.so*; do
              [ -f "$f" ] && LD_LIBRARY_PATH="$stage/lib" ldd "$f" 2>/dev/null | awk '/not found/ {print $1}'
            done | sort -u || true)
  [ -z "$missing" ] && break
  for name in $missing; do
    if [ -e "$vcpkg_lib/$name" ]; then
      echo "bundling $name"
      cp -a "$vcpkg_lib/$name" "$stage/lib/"
      real=$(readlink -f "$vcpkg_lib/$name")
      [ "$real" != "$vcpkg_lib/$name" ] && cp -a "$real" "$stage/lib/"
    fi
  done
done

# Qt's plugins come with RPATHs into the vcpkg tree; point them at lib/.
for f in "$stage"/platforms/*.so "$stage"/styles/*.so; do
  [ -f "$f" ] && patchelf --set-rpath '$ORIGIN/../lib' "$f"
done
# Every bundled library finds its neighbours.
for f in "$stage"/lib/*.so*; do
  [ -f "$f" ] && [ ! -L "$f" ] && patchelf --set-rpath '$ORIGIN' "$f"
done

# Menu entry and icons, shared by the .deb and the AppImage.
cat > "$build/niveleer.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Niveleer
GenericName=Parametric 3D CAD
GenericName[ru]=Параметрическая 3D САПР
Comment=Parametric 3D CAD for 3D printing
Comment[ru]=Параметрическая 3D САПР для 3D-печати
Exec=niveleer %F
Icon=niveleer
Terminal=false
Categories=Graphics;3DGraphics;Engineering;
MimeType=application/x-niveleer-design;
Keywords=CAD;3D;printing;modeling;
EOF
cat > "$build/niveleer-mime.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-niveleer-design">
    <comment>Niveleer design</comment>
    <comment xml:lang="ru">Модель Niveleer</comment>
    <glob pattern="*.mdl"/>
  </mime-type>
</mime-info>
EOF

cat > "$build/niveleer.appdata.xml" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<component type="desktop-application">
  <id>io.github.tired0racoon.niveleer</id>
  <metadata_license>MIT</metadata_license>
  <project_license>MIT</project_license>
  <name>Niveleer</name>
  <summary>Parametric 3D CAD for 3D printing</summary>
  <summary xml:lang="ru">Параметрическая 3D САПР для 3D-печати</summary>
  <description>
    <p>Niveleer is an open-source parametric CAD: sketches with constraints, solid and
    surface features in an editable history, and a path from the design to the slicer
    with print layout, print checks and 3MF export.</p>
  </description>
  <launchable type="desktop-id">io.github.tired0racoon.niveleer.desktop</launchable>
  <url type="homepage">https://github.com/tired0racoon/niveleer</url>
  <provides><binary>niveleer</binary></provides>
  <releases><release version="$version" date="$(date -u +%F)"/></releases>
  <developer id="io.github.tired0racoon"><name>Niveleer contributors</name></developer>
  <content_rating type="oars-1.1"/>
</component>
EOF

# ----- .deb -----
deb="$build/deb"
rm -rf "$deb"
mkdir -p "$deb/opt" "$deb/usr/bin" "$deb/usr/share/applications" "$deb/usr/share/mime/packages" "$deb/usr/share/metainfo" "$deb/DEBIAN"
cp -a "$stage" "$deb/opt/niveleer"
ln -s /opt/niveleer/niveleer "$deb/usr/bin/niveleer"
ln -s /opt/niveleer/niveleer-cli "$deb/usr/bin/niveleer-cli"
cp "$build/niveleer.desktop" "$deb/usr/share/applications/io.github.tired0racoon.niveleer.desktop"
cp "$build/niveleer-mime.xml" "$deb/usr/share/mime/packages/niveleer.xml"
cp "$build/niveleer.appdata.xml" "$deb/usr/share/metainfo/io.github.tired0racoon.niveleer.appdata.xml"
for s in 16 32 48 128 256 512; do
  mkdir -p "$deb/usr/share/icons/hicolor/${s}x${s}/apps"
  cp "app/resources/niveleer-$s.png" "$deb/usr/share/icons/hicolor/${s}x${s}/apps/niveleer.png"
done
size=$(du -sk "$deb" | cut -f1)
cat > "$deb/DEBIAN/control" <<EOF
Package: niveleer
Version: $version
Section: graphics
Priority: optional
Architecture: amd64
Installed-Size: $size
Maintainer: Niveleer contributors <https://github.com/tired0racoon/niveleer>
Homepage: https://github.com/tired0racoon/niveleer
Depends: libc6, libstdc++6, libgl1, libegl1, libx11-6, libx11-xcb1, libxext6, libxrender1, libxi6, libxkbcommon0, libxkbcommon-x11-0, libfontconfig1, libxcb1, libxcb-cursor0, libxcb-glx0, libxcb-icccm4, libxcb-image0, libxcb-keysyms1, libxcb-randr0, libxcb-render0, libxcb-render-util0, libxcb-shape0, libxcb-shm0, libxcb-sync1, libxcb-util1, libxcb-xfixes0, libxcb-xinerama0, libxcb-xkb1
Description: Parametric 3D CAD for 3D printing
 Niveleer is an open-source parametric CAD: sketches with constraints, solid and
 surface features in an editable history, and a path from the design to the
 slicer (print layout, print checks, 3MF export).
EOF
cat > "$deb/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
command -v update-desktop-database >/dev/null && update-desktop-database -q /usr/share/applications || true
command -v update-mime-database >/dev/null && update-mime-database /usr/share/mime || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q /usr/share/icons/hicolor || true
EOF
cp "$deb/DEBIAN/postinst" "$deb/DEBIAN/postrm"
chmod 755 "$deb/DEBIAN/postinst" "$deb/DEBIAN/postrm"
dpkg-deb --root-owner-group --build "$deb" "$dist/niveleer_${version}_amd64.deb"

# ----- portable .tar.gz -----
tar -C "$build" --transform "s,^stage,Niveleer-$version," -czf "$dist/Niveleer-$version-linux-x64.tar.gz" stage

# ----- AppImage -----
appdir="$build/Niveleer.AppDir"
rm -rf "$appdir"
cp -a "$stage" "$appdir"
cp "$build/niveleer.desktop" "$appdir/io.github.tired0racoon.niveleer.desktop"
cp app/resources/niveleer-256.png "$appdir/niveleer.png"
mkdir -p "$appdir/usr/share/metainfo"
cp "$build/niveleer.appdata.xml" "$appdir/usr/share/metainfo/io.github.tired0racoon.niveleer.appdata.xml"
mkdir -p "$appdir/usr/share/applications"
cp "$build/niveleer.desktop" "$appdir/usr/share/applications/io.github.tired0racoon.niveleer.desktop"
cat > "$appdir/AppRun" <<'EOF'
#!/bin/sh
here="$(dirname "$(readlink -f "$0")")"
exec "$here/niveleer" "$@"
EOF
chmod 755 "$appdir/AppRun"
tool="${APPIMAGETOOL:-$build/appimagetool}"
if [ ! -x "$tool" ]; then
  curl -fsSL -o "$tool" https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
  chmod 755 "$tool"
fi
ARCH=x86_64 "$tool" --appimage-extract-and-run "$appdir" "$dist/Niveleer-$version-x86_64.AppImage"

ls -l "$dist"
