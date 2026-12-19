#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes the notices of the included libraries, or an archive with the source code of the LGPL ones.

    third_party.py notices OUTPUT.txt
    third_party.py sources OUTPUT.tar
"""
import hashlib
import io
import json
import pathlib
import posixpath
import re
import sys
import tarfile

from check_licences import REVIEWED

ROOT = pathlib.Path(__file__).resolve().parent.parent
TRIPLET = "x64-linux-fezbeky"
URL = "https://github.com/ew98/fezbeky"
# Only used to build: nothing of them is in the app.
NOT_INCLUDED = re.compile(r"^(vcpkg-.*|pthreads?|dirent|gperf|ffmpeg-bin2c|egl|opengl|libiconv)$")
# Code in Qt's source for other systems, for its own tests and tools, or for its examples.
NOT_BUILT = re.compile(r"^(cmake|examples|util/(?!gradientgen)|src/testinternal|src/3rdparty/"
                       r"(android|gradle|wasm|wintab|D3D12MemoryAllocator)|src/plugins/platforms/cocoa)(/|$)")
LINE = "=" * 78


class Library:
    def __init__(self, document):
        self.name = document.parent.name
        self.folder = document.parent
        packages = json.loads(document.read_text())["packages"]
        port = next(p for p in packages if p["name"].split(":")[0] == self.name)
        self.version = port.get("versionInfo", "").split("#")[0]
        self.licence = REVIEWED.get(self.name) or port.get("licenseConcluded", "")
        self.checksums = [c["checksumValue"].lower() for p in packages for c in p.get("checksums", [])
                          if c["algorithm"] == "SHA512"]

    def lgpl(self):
        return "LGPL" in self.licence


class ThirdParty:
    def __init__(self):
        documents = sorted((ROOT / ".deps/installed" / TRIPLET / "share").glob("*/vcpkg.spdx.json"))
        self.libraries = [Library(d) for d in documents if not NOT_INCLUDED.match(d.parent.name)]
        if not any(library.name == "qtbase" for library in self.libraries):
            sys.exit("The libraries aren't built yet: run ./build.sh first")
        self.downloads = {}
        self.shown = {}  # long licence texts, and the library they were first given for

    def sources(self, library):
        """The downloaded files the library was built from, found by their recorded checksums."""
        if not self.downloads:
            for path in (ROOT / ".deps/vcpkg/downloads").iterdir():
                if path.is_file():
                    self.downloads[hashlib.sha512(path.read_bytes()).hexdigest()] = path
        missing = [c for c in library.checksums if c not in self.downloads]
        if missing or not library.checksums:
            sys.exit(f"{library.name}: its source code isn't in .deps/vcpkg/downloads any more")
        return [self.downloads[c] for c in library.checksums]

    def write_notices(self, output):
        out = [self.introduction(), LINE, "THE LIBRARIES", LINE, ""]
        out += [f"  {l.name} {l.version}: {l.licence}" for l in self.libraries]
        for library in self.libraries:
            out += ["", LINE, f"{library.name} {library.version}", LINE, ""]
            text = self.without_code((library.folder / "copyright").read_text(errors="replace"))
            out.append(self.without_repeats(text, library.name).strip())
        for library in self.libraries:
            if library.name.startswith("qt"):
                out += self.qt_parts(library)
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text("\n".join(out) + "\n")
        print(f"{output}: {len(self.libraries)} libraries, {output.stat().st_size // 1024} KB")

    @staticmethod
    def without_code(text):
        """vcpkg copies whole source files for the licences in their comments. Keeps only those."""
        pieces = re.split(r"^([\w.-]+\.(?:c|h|cpp|hpp|asm|m4)):$", text, flags=re.M)
        out = pieces[0]
        for name, code in zip(pieces[1::2], pieces[2::2]):
            line = r"(?:;|//)" if not name.endswith(".m4") else r"(?:#|dnl\b)"
            comments = re.findall(r"/\*[\s\S]*?\*/|(?:^[ \t]*" + line + r".*\n)+", code, re.M)
            kept = [c.strip() for c in comments if re.search(r"copyright|licen[cs]e|public domain", c, re.I)]
            notice = re.compile(r"^[^\w\n]*(?:dnl )?Copyright (?:\(c\)|©).*$", re.M | re.I)
            lost = set(notice.findall(code)) - set(notice.findall("\n".join(kept)))
            if lost or not kept:
                sys.exit(f"{name}: can't separate the licence from the code: {lost}")
            out += f"From {name}:\n\n" + "\n\n".join(kept) + "\n\n"
        return out

    def without_repeats(self, text, library):
        """Every part of Qt brings its own copy of the same long licences."""
        pieces = re.split(r"^([\w.-]+\.txt):$", text, flags=re.M)
        out = pieces[0]
        for name, licence in zip(pieces[1::2], pieces[2::2]):
            first = self.shown.setdefault(licence.strip(), library)
            repeated = first != library and len(licence) > 1000
            out += f"{name}:" + (f"\n\nThe same text as for {first}.\n\n" if repeated else licence)
        return out

    def introduction(self):
        names = ", ".join(f"{l.name} {l.version}" for l in self.libraries if l.lgpl())
        return f"""Fezbeky uses the libraries below. Fezbeky itself is under the MIT licence; the
libraries keep their own licences, which follow. A few of them come with the
Flatpak runtime instead of the app.

These are under the GNU Lesser General Public License (LGPL):
{names}.

Their source code, with the changes and settings they were built with, is at
{URL}/releases
in the file that ends in -library-sources.tar.

You may change these libraries and use Fezbeky with your changed versions, and
reverse engineer Fezbeky to debug such changes. They are separate files in the
lib folder of the app, so a compatible version can take their place. Fezbeky's
own source code and build instructions are at
{URL}
"""

    def qt_parts(self, library):
        """Qt's source includes code by others, described in qt_attribution.json files."""
        texts, parts = {}, []
        with tarfile.open(self.sources(library)[0]) as archive:
            for member in archive:
                name = member.name.partition("/")[2]
                if not member.isfile() or member.size > 1_000_000:
                    continue
                if name.endswith("qt_attribution.json"):
                    found = json.loads(archive.extractfile(member).read().decode(), strict=False)
                    folder = posixpath.dirname(name)
                    if not NOT_BUILT.match(folder):
                        parts += [(folder, p) for p in (found if isinstance(found, list) else [found])]
                elif re.search(r"licen[cs]e|copying|copyright|[^/]*GPL[^/]*$", name, re.I):
                    texts[name] = archive.extractfile(member).read().decode(errors="replace").strip()
        out, shown = [], {}
        for folder, part in parts:
            title = f"{part['Name']} (part of {library.name})"
            out += ["", LINE, title, LINE, "", f"Licence: {part.get('LicenseId') or part.get('License')}"]
            out += self.lines(part.get("Copyright"))
            files = [posixpath.normpath(f"{folder}/{f}")
                     for f in self.lines(part.get("LicenseFile")) + self.lines(part.get("LicenseFiles"))]
            files += [posixpath.normpath(f"{folder}/{f}") for f in self.lines(part.get("CopyrightFile"))]
            if not files:
                names = re.findall(r"[\w.-]+", re.sub(r"\b(AND|OR|WITH)\b", " ", part.get("LicenseId", "")))
                files = [f"LICENSES/{n}.txt" for n in names]
            for file in files:
                if file not in texts:
                    # Public-domain parts may have no text at all; anything else must have one.
                    if re.search(r"blessing|Public-Domain", part.get("LicenseId", "")):
                        continue
                    sys.exit(f"{library.name}: no text for {title}: {file}")
                first = shown.setdefault(texts[file], title)
                out += ["", texts[file] if first == title else f"The same text as for {first}."]
        return out

    @staticmethod
    def lines(value):
        return [value] if isinstance(value, str) else list(value or [])

    def write_sources(self, output):
        folder = output.name.removesuffix(".tar")
        libraries = [l for l in self.libraries if l.lgpl()]
        sums = []
        output.parent.mkdir(parents=True, exist_ok=True)
        with tarfile.open(output, "w") as archive:
            for library in libraries:
                for path in self.sources(library):
                    archive.add(path, f"{folder}/{library.name}/{path.name}", filter=self.anonymous)
                    sums.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {library.name}/{path.name}")
                own = ROOT / "packaging/vcpkg/ports" / library.name
                recipe = own if own.is_dir() else ROOT / ".deps/vcpkg/ports" / library.name
                archive.add(recipe, f"{folder}/{library.name}/recipe", filter=self.anonymous)
            archive.add(ROOT / "packaging/vcpkg/triplets", f"{folder}/build-settings", filter=self.anonymous)
            archive.add(ROOT / "vcpkg.json", f"{folder}/build-settings/vcpkg.json", filter=self.anonymous)
            self.add_text(archive, f"{folder}/SHA256SUMS", "\n".join(sums) + "\n")
            self.add_text(archive, f"{folder}/README.txt", self.sources_readme(libraries))
        print(f"{output}: {len(libraries)} libraries, {output.stat().st_size // 1_000_000} MB")

    @staticmethod
    def sources_readme(libraries):
        names = "\n".join(f"  {l.name} {l.version} ({l.licence})" for l in libraries)
        return f"""The source code of the LGPL libraries in the Fezbeky package:

{names}

Each folder holds the original source, unchanged, and a "recipe" folder with the
patches and build steps. The recipes are for vcpkg, https://github.com/microsoft/vcpkg,
and build-settings holds the compiler settings and the list of features.

The easiest way to build them is with Fezbeky's own source code, from
{URL}
where ./build.sh uses the same files and recipes. To use a changed library, build
the package again with it, or put a compatible .so file in the app's lib folder.
"""

    @staticmethod
    def anonymous(info):
        """Nothing about the computer that made the archive."""
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        return info

    @staticmethod
    def add_text(archive, name, text):
        data = text.encode()
        info = tarfile.TarInfo(name)
        info.size = len(data)
        archive.addfile(info, io.BytesIO(data))


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("notices", "sources"):
        sys.exit(__doc__)
    tool = ThirdParty()
    (tool.write_notices if sys.argv[1] == "notices" else tool.write_sources)(pathlib.Path(sys.argv[2]))
