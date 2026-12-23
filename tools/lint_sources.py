#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fails on missing SPDX headers, hardcoded app folders or files that clang-format would change."""
import pathlib
import re
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parent.parent

# Code that touches the user's video folders. It may list, stat and read, nothing else.
READ_ONLY_CODE = ("src/library/", "src/decoder/", "src/worker/ScanTask.cpp", "src/player/PlayerHost.cpp")
WRITE_CALLS = re.compile(
    r"O_WRONLY|O_RDWR|O_CREAT|O_TRUNC|O_APPEND|\bp?write\(|\bfwrite\(|\bfopen\(|\brename(at)?\(|"
    r"\bunlink(at)?\(|\bremove\(|\brmdir\(|\bmkdir(at)?\(|\bf?chmod(at)?\(|\bf?chown(at)?\(|"
    r"\butime|\bfutimens\(|\bf?truncate\(|\bsymlink(at)?\(|\blink(at)?\(|WriteOnly|ReadWrite|Append\b|"
    r"setPermissions|mkpath|removeRecursively|std::filesystem::(remove|rename|create_|copy|permissions|"
    r"last_write_time|resize_file)|\bofstream\b|\bQSaveFile\b")
problems = []
cpp = []
for folder in ("src", "tests", "tools", "packaging"):
    for path in sorted((root / folder).rglob("*")):
        if path.suffix not in {".cpp", ".hpp", ".in", ".qml", ".py", ".sh"} or "linux" in path.parts:
            continue
        text = path.read_text()
        name = path.relative_to(root)
        if "SPDX-License-Identifier: MIT" not in "\n".join(text.splitlines()[:3]):
            problems.append(f"{name}: no SPDX line")
        if path.suffix in {".cpp", ".hpp"}:
            cpp.append(str(path))
            relative = str(name)
            if relative.startswith(READ_ONLY_CODE):
                for number, line in enumerate(text.splitlines(), 1):
                    code = line.split("//")[0]
                    if WRITE_CALLS.search(code):
                        problems.append(f"{name}:{number}: writes to files, but this code may only read video folders")
            if folder == "src" and re.search(r'"[^"\n]*(\.local/share|\.config/|/home/|/media|/run/media|/mnt)', text):
                problems.append(f"{name}: hardcoded folder")
result = subprocess.run(["clang-format", "--dry-run", "--Werror", *cpp], capture_output=True, text=True)
if result.returncode:
    problems.append(result.stderr.strip())
print("\n".join(problems) or f"{len(cpp)} C++ files are clean")
sys.exit(bool(problems))
