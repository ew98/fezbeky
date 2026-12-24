#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Deletes what a build leaves behind and no later build uses. build.sh runs it by itself.

    tidy.py before    what an earlier build, or one that failed, left behind
    tidy.py after     that, and downloads and compiled files that aren't used any more

Only the build's own files are deleted. Finished packages in dist/ are never touched.
"""
import pathlib
import shutil
import subprocess
import sys

from third_party import ThirdParty

ROOT = pathlib.Path(__file__).resolve().parent.parent
VCPKG = ROOT / ".deps/vcpkg"
# Compiling the libraries leaves these; the finished ones are in .deps/installed.
LIBRARY_LEFTOVERS = [VCPKG / "buildtrees", VCPKG / "packages"]
# The steps between the compiled app and dist/fezbeky.flatpak. Each package makes them again.
FLATPAK_LEFTOVERS = [ROOT / "build/flatpak" / name for name in ("app", "repo", "stage", "staging", "state")]


class Tidy:
    def __init__(self):
        self.freed = 0

    def before(self):
        for folder in LIBRARY_LEFTOVERS + FLATPAK_LEFTOVERS:
            self.delete(folder)

    def after(self):
        self.before()
        self.delete_unused_downloads()
        self.delete_unused_objects()

    def delete_unused_downloads(self):
        """Keeps the source code that the licence notices and a release need."""
        third_party = ThirdParty()
        needed = {path for library in third_party.libraries if library.lgpl() or library.name.startswith("qt")
                  for path in third_party.sources(library)}
        for path in (VCPKG / "downloads").iterdir():
            if path.is_file() and path not in needed:
                self.delete(path)

    def delete_unused_objects(self):
        """Compiled files whose source file was renamed or removed."""
        for ninja in (ROOT / "build").glob("*/build.ninja"):
            before = self.size(ninja.parent)
            subprocess.run(["ninja", "-C", ninja.parent, "-t", "cleandead"], check=True, stdout=subprocess.DEVNULL)
            self.freed += before - self.size(ninja.parent)

    def delete(self, path):
        if not path.exists():
            return
        self.freed += self.size(path)
        if path.is_dir():
            shutil.rmtree(path)
        else:
            path.unlink()

    @staticmethod
    def size(path):
        """What it takes up on disk. A file with several names counts once, as in du."""
        files = [path] if path.is_file() else path.rglob("*")
        return sum({(s.st_dev, s.st_ino): s.st_blocks * 512 for s in (f.lstat() for f in files)}.values())


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("before", "after"):
        sys.exit(__doc__)
    tidy = Tidy()
    (tidy.before if sys.argv[1] == "before" else tidy.after)()
    if tidy.freed >= 1_000_000:
        print(f"Cleaned up {tidy.freed / 1e9:.1f} GB of leftovers" if tidy.freed >= 1e9
              else f"Cleaned up {tidy.freed // 1_000_000} MB of leftovers")
