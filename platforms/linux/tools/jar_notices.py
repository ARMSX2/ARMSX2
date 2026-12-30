# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

"""Preserve embedded notices when Native Image replaces the jars."""

from pathlib import Path
import re
import sys
import zipfile


def collect(jars, output):
    notices = {}
    for jar in sorted(jars.glob("*.jar")):
        with zipfile.ZipFile(jar) as archive:
            for name in sorted(archive.namelist()):
                if re.fullmatch(r".*\b(license|notice|copyright)(\.txt|\.md)?", Path(name).name, re.I):
                    text = archive.read(name)
                    if text:
                        notices.setdefault(text, []).append(f"{jar.name}: {name}")
    with (output / "libraries.txt").open("wb") as out:
        for text, entries in notices.items():
            out.write(("\n".join(entries) + "\n\n").encode())
            out.write(text + b"\n\n")


if __name__ == "__main__":
    collect(*map(Path, sys.argv[1:]))
