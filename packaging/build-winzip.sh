#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
# Make <build>/gtty-<version>-windows-x64.zip: a folder "gtty" holding gtty.exe,
# gtty-cli.exe and everything of GTK, Hamlib and the other libraries they need, to be
# unpacked anywhere on a Windows 10 or 11 PC and run from there. Experimental.
#
#   packaging/build-winzip.sh
#
# BUILD        the CMake build directory with src/gui/gtty.exe (default build-win)
# WIN_SYSROOT  what packaging/fetch-win-sysroot.py made, when cross-compiling (default
#              ~/.cache/gtty/win-sysroot); not used in an MSYS2 UCRT64 shell, where the
#              libraries are the installed ones ($MINGW_PREFIX)
# OBJDUMP      the objdump that reads Windows programs (default: the cross compiler's,
#              or objdump in MSYS2)
#
# GTK and GIO look for their files relative to their own DLLs, so the folder needs no
# installing and no environment.
set -eu
cd "$(dirname "$0")/.."

# the cross compiler's programs, where its packages were unpacked without installing them
[ -d "$HOME/.cache/gtty/cross/root/usr/bin" ] && PATH=$PATH:$HOME/.cache/gtty/cross/root/usr/bin
BUILD=${BUILD:-build-win}
if [ -n "${MINGW_PREFIX:-}" ] && [ -z "${WIN_SYSROOT:-}" ]; then
    PREFIX=$MINGW_PREFIX
    OBJDUMP=${OBJDUMP:-objdump}
else
    PREFIX=${WIN_SYSROOT:-$HOME/.cache/gtty/win-sysroot}/ucrt64
    OBJDUMP=${OBJDUMP:-${WIN_CROSS-x86_64-w64-mingw32ucrt-}objdump}
fi
[ -f "$PREFIX/bin/libgtk-4-1.dll" ] || { echo "no GTK 4 in $PREFIX" >&2; exit 1; }
[ -f "$BUILD/src/gui/gtty.exe" ] || { echo "no $BUILD/src/gui/gtty.exe: build it first (cmake/toolchain-mingw-ucrt64.cmake)" >&2; exit 1; }

VERSION=${VERSION:-$(sed -n 's/^set(CPACK_PACKAGE_VERSION "\(.*\)")$/\1/p' "$BUILD/CPackConfig.cmake")}
[ -n "$VERSION" ] || { echo "no version in $BUILD/CPackConfig.cmake" >&2; exit 1; }
NAME=gtty-$VERSION-windows-x64
STAGE=$BUILD/winzip
OUT=$STAGE/gtty
rm -rf "$STAGE"
mkdir -p "$OUT/lib/gdk-pixbuf-2.0/2.10.0" "$OUT/share/glib-2.0/schemas" \
         "$OUT/share/icons/hicolor" "$OUT/share/doc/gtty"

cp "$BUILD/src/gui/gtty.exe" "$BUILD/src/cli/gtty-cli.exe" "$OUT/"

# Every DLL those need, and theirs: whatever of it the libraries' prefix has. The rest
# is Windows' own, except that a missing lib*.dll is ours to notice.
needs() {
    "$OBJDUMP" -p "$1" | sed -n 's/^[[:space:]]*DLL Name: //p'
}
todo=$(find "$OUT" -name '*.exe' -o -name '*.dll')
count=0
while [ -n "$todo" ]; do
    next=
    for f in $todo; do
        for dll in $(needs "$f"); do
            [ -e "$OUT/$dll" ] && continue
            if [ -f "$PREFIX/bin/$dll" ]; then
                cp "$PREFIX/bin/$dll" "$OUT/"
                next="$next $OUT/$dll"
                count=$((count + 1))
            else
                case $dll in
                lib*) echo "$(basename "$f") needs $dll, which is not in $PREFIX/bin" >&2; exit 1 ;;
                esac
            fi
        done
    done
    todo=$next
done

# Settings schemas GTK reads at startup
for s in "$PREFIX"/share/glib-2.0/schemas/org.gtk.gtk4.Settings.*.xml \
         "$PREFIX"/share/glib-2.0/schemas/org.gnome.desktop.interface.gschema.xml \
         "$PREFIX"/share/glib-2.0/schemas/org.gnome.desktop.enums.xml; do
    [ -f "$s" ] && cp "$s" "$OUT/share/glib-2.0/schemas/"
done
glib-compile-schemas "$OUT/share/glib-2.0/schemas"
# no image loaders besides gdk-pixbuf's built-in ones: GTK draws its own SVG
: > "$OUT/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"
# the symbolic icons (arrows of the drop-downs, the check marks)
if [ -d "$PREFIX/share/icons/Adwaita/symbolic" ]; then
    mkdir -p "$OUT/share/icons/Adwaita"
    cp "$PREFIX/share/icons/Adwaita/index.theme" "$OUT/share/icons/Adwaita/"
    cp -R "$PREFIX/share/icons/Adwaita/symbolic" "$OUT/share/icons/Adwaita/"
fi
[ -f "$PREFIX/share/icons/hicolor/index.theme" ] \
    && cp "$PREFIX/share/icons/hicolor/index.theme" "$OUT/share/icons/hicolor/"
# gtty's own icon, for the window and the About box
mkdir -p "$OUT/share/icons/hicolor/scalable/apps" "$OUT/share/icons/hicolor/256x256/apps"
cp data/io.github.gtty.svg "$OUT/share/icons/hicolor/scalable/apps/"
cp data/io.github.gtty.png "$OUT/share/icons/hicolor/256x256/apps/"

# fontconfig's configuration: only read when Pango is told to use fontconfig, which
# main.cpp does under Wine
if [ -d "$PREFIX/etc/fonts" ]; then
    mkdir -p "$OUT/etc"
    cp -RL "$PREFIX/etc/fonts" "$OUT/etc/"
fi

cp README.md LICENSE packaging/copyright "$OUT/share/doc/gtty/"
# the libraries' own licences (LGPL for most): MSYS2 keeps them by package
[ -d "$PREFIX/share/licenses" ] && cp -R "$PREFIX/share/licenses" "$OUT/share/"
[ -f "$PREFIX/share/doc/hamlib/COPYING.LIB" ] && mkdir -p "$OUT/share/licenses/hamlib" \
    && cp "$PREFIX/share/doc/hamlib/COPYING" "$PREFIX/share/doc/hamlib/COPYING.LIB" "$OUT/share/licenses/hamlib/"

rm -f "$BUILD/$NAME.zip"
(cd "$STAGE" && zip -qr "../$NAME.zip" gtty)
echo "$BUILD/$NAME.zip: $count libraries, $(du -sh "$OUT" | cut -f1) unpacked" >&2
echo "$BUILD/$NAME.zip"
