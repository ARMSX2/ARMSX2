#!/usr/bin/env python3
"""Copy the string catalogue for an App Store build, without the texts that only code it leaves out uses.

    python3 app_store_strings.py <Localizable.xcstrings> <output> [--ps2-mode]
"""

import json
import re
import sys
from pathlib import Path

IOS = Path(__file__).resolve().parents[1]


def built(text, switches):
    """The lines of a source file which a build with these switches compiles. Any other gate keeps all its sides."""
    kept, stack = [], []
    for line in text.split("\n"):
        word = line.strip()
        if word.startswith("#if"):
            gate = re.fullmatch(r"#(?:if (!?)|if(n?)def )(\w+)", word)
            on = switches.get(gate[3]) if gate else None
            stack.append(on if on is None else on != bool(gate[1] or gate[2]))
        elif word.startswith("#el"):
            stack[-1] = not stack[-1] if stack[-1] is not None and word.split()[0] == "#else" else None
        elif word.startswith("#endif"):
            stack.pop()
        elif False not in stack:
            kept.append(line)
    return "\n".join(kept)


def main(source, output, *options):
    switches = {"ARMSX2_APP_STORE": True, "ARMSX2_PS2_MODE": "--ps2-mode" in options}
    with open(source, encoding="utf-8") as fh:
        catalogue = json.load(fh)
    files = [
        path.read_text(encoding="utf-8")
        for folder in ("Swift", "Bridge", "Runtime")
        for path in (IOS / folder).rglob("*")
        if path.suffix in (".swift", ".mm", ".h")
    ]
    every = "\n".join(files)
    kept = "\n".join(built(text, switches) for text in files)

    def left_out(key):
        literal = '"%s"' % key.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
        return ("PS2 Mode" in key and not switches["ARMSX2_PS2_MODE"]) or (literal in every and literal not in kept)

    catalogue["strings"] = {key: value for key, value in catalogue["strings"].items() if not left_out(key)}
    with open(output, "w", encoding="utf-8") as fh:
        json.dump(catalogue, fh, ensure_ascii=False)


if __name__ == "__main__":
    main(*sys.argv[1:])
