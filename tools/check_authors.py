#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
"""Checks that everybody with a commit is in AUTHORS.

A name in git is accounted for when a line of [Developers] is that name, or begins
with it followed by a comma or " (", or when [Aliases] gives it as another spelling
of such a name. Merges are left out (a pull request's merge commit in CI carries a
name its author may never have committed under), and so are the programs that are
named as co-authors.

The check is for this project's own repository, so outside GitHub's CI it runs only
when asked to (--always, or GTTY_CHECK_AUTHORS=1) and otherwise exits 77, which ctest
reads as "skipped": a distribution builds from a repository of its own, whose
packaging commits are not this project's to list. In CI a tree without git history
is an error, so that the check cannot go missing there unnoticed.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOTS = re.compile(r"copilot|claude|\[bot\]$|^github-actions$|^dependabot", re.I)


def read_authors(path):
    sections, section = {}, None
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            m = re.fullmatch(r"\[(.*)\]", line)
            if m:
                section = m.group(1)
                continue
            sections.setdefault(section, []).append(line)
    return sections


def git_names():
    out = subprocess.run(
        ["git", "-C", ROOT, "log", "--no-merges",
         "--format=%an%n%(trailers:key=Co-authored-by,valueonly)"],
        capture_output=True, text=True)
    if out.returncode != 0:
        return None
    names = set()
    for line in out.stdout.splitlines():
        name = re.sub(r"\s*<[^>]*>\s*$", "", line).strip()
        if name and not BOTS.search(name):
            names.add(name)
    return names


def main():
    sections = read_authors(os.path.join(ROOT, "AUTHORS"))
    developers = sections.get("Developers", [])
    aliases = {}
    for line in sections.get("Aliases", []):
        if "=" not in line:
            sys.exit(f"AUTHORS: [Aliases] line without '=': {line}")
        alias, name = (s.strip() for s in line.split("=", 1))
        aliases[alias] = name

    def listed(name):
        return any(d == name or d.startswith(name + ",") or d.startswith(name + " (")
                   for d in developers)

    bad = [f"{a} = {n}" for a, n in aliases.items() if not listed(n)]
    if bad:
        sys.exit("AUTHORS: an alias points at a name that is not in [Developers]: " + "; ".join(bad))
    in_ci = os.environ.get("GITHUB_ACTIONS") == "true"
    if not (in_ci or "--always" in sys.argv[1:] or os.environ.get("GTTY_CHECK_AUTHORS") == "1"):
        print("not in CI: run with --always to check the names in git against AUTHORS")
        return 77
    names = git_names()
    if not names:
        print("no git history here: nothing to check")
        return 1 if in_ci else 77
    missing = sorted(n for n in names if not listed(aliases.get(n, n)))
    if missing:
        print("These names have commits and are not in AUTHORS:")
        for n in missing:
            print("  " + n)
        print("Add each to [Developers], or to [Aliases] if the person is already there.")
        return 1
    print(f"{len(names)} names in git, all in AUTHORS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
