#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Fetch the Windows builds of the libraries a cross-compiled gtty links against and
ships with, from the MSYS2 package repository.

    packaging/fetch-win-sysroot.py [DIR]

DIR (default $WIN_SYSROOT, else ~/.cache/gtty/win-sysroot) ends up holding
DIR/ucrt64/{bin,lib,include,share}: what cmake/toolchain-mingw-ucrt64.cmake compiles
against and what packaging/build-winzip.sh copies the DLLs from. Packages already
unpacked there are skipped, so it is cheap to run again.

Hamlib is not among MSYS2's packages: packaging/build-win-hamlib.sh builds it into the
same directory.

These are MSYS2's UCRT64 packages, built for the Universal C runtime, so the compiler
has to target it as well: Debian's and Ubuntu's g++-mingw-w64-ucrt64
(x86_64-w64-mingw32ucrt-g++), not the older MSVCRT one.

Needs only Python 3 and a tar that reads .zst (GNU tar with zstd installed).
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import urllib.request

REPO = os.environ.get("MSYS2_REPO", "https://mirror.msys2.org/mingw/ucrt64")
ENV = "ucrt64"
PREFIX = "mingw-w64-ucrt-x86_64-"

# Linked against, or needed at run time, with everything they depend on.
ROOTS = [
    "gtk4",
    "libadwaita",
    "portaudio",
    "fftw",
    "libsamplerate",
    "libsndfile",
    "sqlite",                  # sqlite3.pc and the library (MSYS2 calls the package sqlite)
    "curl",                    # callbook lookups, log uploads
    "codec2",
    "libusb",                  # Hamlib's USB backends
    "adwaita-icon-theme",
    "librsvg",                 # the SVG icons
]
ALONE = []


def log(msg):
    print(msg, file=sys.stderr, flush=True)


def fetch(url, dest):
    tmp = dest + ".part"
    with urllib.request.urlopen(url) as r, open(tmp, "wb") as f:
        while chunk := r.read(1 << 20):
            f.write(chunk)
    os.replace(tmp, dest)


def read_db(cache):
    """{name: {filename, sha256, depends, provides}} from the repository's database."""
    db = os.path.join(cache, ENV + ".db")
    try:
        fetch(f"{REPO}/{ENV}.db", db)
    except OSError as e:                   # offline, or the mirror is having a moment
        if not os.path.exists(db):
            sys.exit(f"{REPO}/{ENV}.db: {e}")
        log(f"{REPO}/{ENV}.db: {e}; going by the copy from last time")
    pkgs = {}
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(["tar", "-xf", db, "-C", tmp], check=True)
        for entry in os.listdir(tmp):
            desc = os.path.join(tmp, entry, "desc")
            if not os.path.isfile(desc):
                continue
            fields, key = {}, None
            with open(desc, encoding="utf-8") as f:
                for line in f:
                    line = line.strip()
                    if re.fullmatch(r"%[A-Z0-9]+%", line):
                        key = line.strip("%")
                        fields[key] = []
                    elif line and key:
                        fields[key].append(line)
            pkgs[fields["NAME"][0]] = {
                "filename": fields["FILENAME"][0],
                "sha256": fields["SHA256SUM"][0],
                "depends": fields.get("DEPENDS", []),
                "provides": fields.get("PROVIDES", []),
            }
    return pkgs


def bare(dep):
    """A dependency without its version constraint."""
    return re.split(r"[<>=]", dep, maxsplit=1)[0]


def closure(pkgs, roots):
    provided = {}
    for name, p in pkgs.items():
        for prov in p["provides"]:
            provided.setdefault(bare(prov), name)
    want, todo = [], list(roots)
    while todo:
        name = todo.pop()
        if name not in pkgs:
            name = provided.get(name) or sys.exit(f"no package provides {name}")
        if name in want:
            continue
        want.append(name)
        todo += [bare(d) for d in pkgs[name]["depends"]]
    return sorted(want)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


def main():
    root = os.path.abspath(
        sys.argv[1] if len(sys.argv) > 1
        else os.environ.get("WIN_SYSROOT")
        or os.path.expanduser("~/.cache/gtty/win-sysroot"))
    cache = os.path.join(root, "packages")
    done_dir = os.path.join(root, "installed")
    os.makedirs(cache, exist_ok=True)
    os.makedirs(done_dir, exist_ok=True)

    log(f"reading {REPO}/{ENV}.db")
    pkgs = read_db(cache)
    want = closure(pkgs, [PREFIX + r for r in ROOTS])
    want += [PREFIX + a for a in ALONE if PREFIX + a not in want]

    fetched = 0
    for name in want:
        p = pkgs[name]
        stamp = os.path.join(done_dir, p["filename"])
        if os.path.exists(stamp):
            continue
        # an older version's stamp goes, so the directory says what is there
        for old in os.listdir(done_dir):
            if re.sub(r"-[^-]+-[^-]+-any\.pkg\.tar\.\w+$", "", old) == name:
                os.remove(os.path.join(done_dir, old))
        archive = os.path.join(cache, p["filename"])
        if not os.path.exists(archive) or sha256(archive) != p["sha256"]:
            log(f"fetching {p['filename']}")
            fetch(f"{REPO}/{p['filename']}", archive)
            if sha256(archive) != p["sha256"]:
                os.remove(archive)
                sys.exit(f"{p['filename']}: checksum does not match the repository's")
        subprocess.run(["tar", "-xf", archive, "-C", root, "--anchored", "--exclude=.*"], check=True)
        os.remove(archive)                 # the stamp records it; the files are unpacked
        open(stamp, "w").close()
        fetched += 1

    # OpenSSL's .pc files leave the prefix to the pkg-config of MSYS2, which works it out
    # from where the file is; any other reads "prefix=${prefix}" as nothing at all.
    pc_dir = os.path.join(root, ENV, "lib", "pkgconfig")
    for name in os.listdir(pc_dir):
        path = os.path.join(pc_dir, name)
        with open(path, encoding="utf-8") as f:
            text = f.read()
        fixed = re.sub(r"(?m)^prefix=\$\{prefix\}$", f"prefix=/{ENV}", text)
        if fixed != text:
            with open(path, "w", encoding="utf-8") as f:
                f.write(fixed)

    log(f"{root}: {len(want)} packages, {fetched} new")
    print(os.path.join(root, ENV))


if __name__ == "__main__":
    main()
