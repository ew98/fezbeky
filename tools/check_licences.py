#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fails if an installed dependency has a disallowed licence, or if FFmpeg or libmpv is a GPL build."""
import json
import pathlib
import re
import sys

ALLOWED = {
    "0BSD", "AFL-2.1", "Apache-2.0", "BSD-1-Clause", "BSD-2-Clause", "BSD-3-Clause", "blessing", "bzip2-1.0.6", "BSL-1.0",
    "curl", "FTL", "HPND", "HPND-sell-variant", "ICU", "IJG", "ISC", "libpng-2.0", "LGPL-2.0-only",
    "LGPL-2.0-or-later", "LGPL-2.1-only", "LGPL-2.1-or-later", "LGPL-3.0-only", "LGPL-3.0-or-later", "MIT",
    "MIT-Modern-Variant", "MIT-0", "Unicode-3.0", "Unlicense", "X11", "Zlib", "CC0-1.0",
}
# Ports whose vcpkg metadata has no licence, or lists more than what we link. Each was read by hand.
REVIEWED = {
    "ffmpeg": "LGPL-2.1-or-later",  # build flags are checked below
    "qtbase": "LGPL-3.0-only", "qtdeclarative": "LGPL-3.0-only", "qtsvg": "LGPL-3.0-only",
    "double-conversion": "BSD-3-Clause", "libb2": "CC0-1.0",
    "pkgconf": "ISC AND BSD-2-Clause",  # a build tool whose library gets copied along
    # These install no code on Linux: the system's own library is used.
    "egl": "MIT", "libiconv": "MIT", "opengl": "MIT", "opengl-registry": "MIT", "pthread": "MIT",
    "qtshadertools": "LGPL-3.0-only", "qtlanguageserver": "LGPL-3.0-only",
}
BUILD_ONLY = re.compile(r"^(vcpkg-.*|pthreads|dirent|gperf|pkgconf|ffmpeg-bin2c)$")


class LicenceCheck:
    def __init__(self, installed):
        self.installed = installed
        self.problems = []

    def allowed(self, expression):
        expression = expression.strip()
        while expression.startswith("(") and self.closes_at_end(expression):
            expression = expression[1:-1].strip()
        for operator, combine in ((" OR ", any), (" AND ", all)):
            parts = self.split(expression, operator)
            if len(parts) > 1:
                return combine(self.allowed(part) for part in parts)
        return expression.split(" WITH ")[0] in ALLOWED

    @staticmethod
    def closes_at_end(text):
        depth = 0
        for index, char in enumerate(text):
            depth += (char == "(") - (char == ")")
            if depth == 0:
                return index == len(text) - 1
        return False

    @staticmethod
    def split(text, operator):
        parts, depth, start = [], 0, 0
        for index, char in enumerate(text):
            depth += (char == "(") - (char == ")")
            if depth == 0 and text.startswith(operator, index):
                parts.append(text[start:index])
                start = index + len(operator)
        return parts + [text[start:]]

    def check_ports(self):
        documents = sorted((self.installed / "share").glob("*/vcpkg.spdx.json"))
        if not documents:
            self.problems.append(f"no packages found in {self.installed}")
        for document in documents:
            port = document.parent.name
            if BUILD_ONLY.match(port):
                continue
            packages = json.loads(document.read_text())["packages"]
            declared = next((p.get("licenseConcluded") for p in packages if p["name"].split(":")[0] == port), None)
            licence = REVIEWED.get(port) or declared or "NOASSERTION"
            if not self.allowed(licence):
                self.problems.append(f"{port}: licence not allowed or not reviewed: {licence}")

    def check_binary(self, name, forbidden, required):
        files = [f for f in (self.installed / "lib").glob(f"{name}.so*") if not f.is_symlink()]
        if not files:
            self.problems.append(f"{name}: no shared library found")
        for path in files:
            data = path.read_bytes()
            for text in forbidden:
                if text in data:
                    self.problems.append(f"{path.name}: built with {text.decode()}")
            for text in required:
                if text not in data:
                    self.problems.append(f"{path.name}: expected to find {text.decode()}")

    def run(self):
        self.check_ports()
        for name in ("libavcodec", "libavformat", "libavfilter", "libavutil", "libswscale", "libswresample"):
            self.check_binary(name, [b"--enable-gpl", b"--enable-nonfree"], [b"--disable-network", b"LGPL version"])
        self.check_binary("libmpv", [b"-Dgpl=true"], [b"-Dgpl=false"])
        print("\n".join(self.problems) or "All licences are allowed; FFmpeg and libmpv are LGPL builds")
        return bool(self.problems)


if __name__ == "__main__":
    sys.exit(LicenceCheck(pathlib.Path(sys.argv[1])).run())
