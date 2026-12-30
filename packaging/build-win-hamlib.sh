#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
# Build Hamlib for 64-bit Windows into the directory packaging/fetch-win-sysroot.py
# made: MSYS2 has no Hamlib package, so this is the one library of gtty's that is
# compiled here.
#
#   packaging/build-win-hamlib.sh
#
# WIN_SYSROOT     the sysroot (default ~/.cache/gtty/win-sysroot)
# WIN_CROSS       the cross compiler's prefix (default x86_64-w64-mingw32ucrt-);
#                 empty in an MSYS2 UCRT64 shell, where the compiler is the native one
#                 and WIN_SYSROOT is not used (it installs into $MINGW_PREFIX)
# HAMLIB_VERSION  which release (default below, with its checksum)
# HAMLIB_STAGE    in MSYS2 only: a directory that keeps a copy of what was installed,
#                 apart from pacman's files. When it holds this version, Hamlib is
#                 copied from it and not built (the CI job caches it: the build is
#                 seven minutes there).
#
# Skipped when that version is already there. Needs curl, tar, make and the compiler.
set -eu

# the cross compiler's programs, where its packages were unpacked without installing them
[ -d "$HOME/.cache/gtty/cross/root/usr/bin" ] && PATH=$PATH:$HOME/.cache/gtty/cross/root/usr/bin
HAMLIB_VERSION=${HAMLIB_VERSION:-4.6.5}
HAMLIB_SHA256=${HAMLIB_SHA256:-90d6f1dba59417c00f8f4545131c7efd31930cd0e178598980a8210425e3852e}
URL=https://github.com/Hamlib/Hamlib/releases/download/$HAMLIB_VERSION/hamlib-$HAMLIB_VERSION.tar.gz

if [ -n "${MINGW_PREFIX:-}" ] && [ -z "${WIN_SYSROOT:-}" ]; then
    # on Windows, in MSYS2: next to the packages pacman installed
    DESTDIR=
    PREFIX=$MINGW_PREFIX
    HOST=
    WORK=${TMPDIR:-/tmp}/gtty-hamlib
    STAGE=${HAMLIB_STAGE:-}
else
    STAGE=
    WIN_SYSROOT=${WIN_SYSROOT:-$HOME/.cache/gtty/win-sysroot}
    WIN_CROSS=${WIN_CROSS-x86_64-w64-mingw32ucrt-}
    [ -d "$WIN_SYSROOT/ucrt64/lib/pkgconfig" ] || { echo "no $WIN_SYSROOT: run packaging/fetch-win-sysroot.py first" >&2; exit 1; }
    command -v "${WIN_CROSS}gcc" >/dev/null || { echo "no ${WIN_CROSS}gcc (g++-mingw-w64-ucrt64)" >&2; exit 1; }
    DESTDIR=$WIN_SYSROOT
    PREFIX=/ucrt64                 # as MSYS2's own packages: their .pc files say the same
    HOST=--host=${WIN_CROSS%-}
    WORK=$WIN_SYSROOT/build
    # the libraries Hamlib looks for (libusb) are the sysroot's, never this system's
    export PKG_CONFIG_SYSROOT_DIR=$WIN_SYSROOT
    export PKG_CONFIG_LIBDIR=$WIN_SYSROOT/ucrt64/lib/pkgconfig:$WIN_SYSROOT/ucrt64/share/pkgconfig
    export CPPFLAGS="-I$WIN_SYSROOT/ucrt64/include ${CPPFLAGS:-}"
    export LDFLAGS="-L$WIN_SYSROOT/ucrt64/lib ${LDFLAGS:-}"
fi

STAMP=$DESTDIR$PREFIX/share/doc/hamlib/gtty-built-$HAMLIB_VERSION
if [ -f "$STAMP" ] && [ -f "$DESTDIR$PREFIX/lib/pkgconfig/hamlib.pc" ]; then
    echo "Hamlib $HAMLIB_VERSION is already in $DESTDIR$PREFIX" >&2
    exit 0
fi

# A copy from an earlier build, with its own stamp: a stage that was cut short has none.
if [ -n "$STAGE" ] && [ -f "$STAGE$STAMP" ] && [ -f "$STAGE$PREFIX/lib/pkgconfig/hamlib.pc" ]; then
    cp -a "$STAGE$PREFIX/." "$PREFIX/"
    echo "Hamlib $HAMLIB_VERSION copied from $STAGE into $PREFIX" >&2
    exit 0
fi

mkdir -p "$WORK"
TARBALL=$WORK/hamlib-$HAMLIB_VERSION.tar.gz
if [ ! -f "$TARBALL" ]; then
    curl -fL --retry 3 -o "$TARBALL.part" "$URL"
    mv "$TARBALL.part" "$TARBALL"
fi
echo "$HAMLIB_SHA256  $TARBALL" | sha256sum -c - >&2 || { rm -f "$TARBALL"; exit 1; }

# Hamlib 4.6 is C as compilers took it before GCC 15 made C23 the default, and one of
# its Windows files uses assert() without its header.
export CFLAGS="${CFLAGS:--O2} -std=gnu17 -include assert.h"

SRC=$WORK/hamlib-$HAMLIB_VERSION
rm -rf "$SRC"
tar -xzf "$TARBALL" -C "$WORK"
cd "$SRC"
# No static library (gtty ships the DLL), no C++ or scripting bindings, and no
# WinRadio backend, which wants a vendor DLL of its own.
./configure $HOST --prefix="$PREFIX" --disable-static --enable-shared \
    --without-cxx-binding --disable-winradio --without-readline --without-indi >&2
make -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)" >&2
if [ -n "$STAGE" ]; then
    # into the stage first, then from there: what is installed is what a later run copies
    rm -rf "$STAGE"
    make install DESTDIR="$STAGE" >&2
    mkdir -p "$(dirname "$STAGE$STAMP")"
    : > "$STAGE$STAMP"
    cp -a "$STAGE$PREFIX/." "$PREFIX/"
else
    make install DESTDIR="$DESTDIR" >&2
    mkdir -p "$(dirname "$STAMP")"
    : > "$STAMP"
fi
echo "Hamlib $HAMLIB_VERSION installed in $DESTDIR$PREFIX" >&2
