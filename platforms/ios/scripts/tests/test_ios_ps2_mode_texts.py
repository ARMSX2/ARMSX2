"""Every text PS2 Mode shows is in the app's string catalog, in every language the app has."""

import json
import re
import unittest
from pathlib import Path

IOS = Path(__file__).resolve().parents[2]
CATALOG = IOS / "assets" / "resources" / "Localizable.xcstrings"
LANGUAGES = {"ar", "ckb", "de", "es", "fr", "it", "ja", "ko", "pt", "zh-Hans"}
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
# Helpers that pass their second argument to ps2Text.
HELPER = re.compile(r'\b(?:item|row)\("[^"]*", "((?:[^"\\]|\\.)*)"')


def texts(source):
    """The literals in the calls of ps2Text(...), nested parentheses and choices between two included."""
    source = re.sub(r"^\s*//.*$", "", source, flags=re.M)
    found = set(HELPER.findall(source)) if "ps2Text(title)" in source else set()
    for call in re.finditer(r"\bps2Text\(", source):
        depth, at = 1, call.end()
        while depth and at < len(source):
            literal = LITERAL.match(source, at)
            if literal:
                # What is compared or indexed is not shown, and an interpolated one is made of others.
                if "\\(" not in literal[1]:
                    found.add(literal[1])
                at = literal.end()
                continue
            depth += {"(": 1, ")": -1}.get(source[at], 0)
            at += 1
    return {t.replace("\\n", "\n").replace('\\"', '"') for t in found}


class PS2ModeTexts(unittest.TestCase):
    def test_every_text_is_translated(self):
        strings = json.loads(CATALOG.read_text(encoding="utf-8"))["strings"]
        used = {t: p.name for p in (IOS / "Swift" / "PS2Mode").glob("*.swift") for t in texts(p.read_text(encoding="utf-8"))}
        self.assertGreater(len(used), 150)
        for text, name in sorted(used.items()):
            with self.subTest(text=text, file=name):
                self.assertIn(text, strings)
                self.assertLessEqual(LANGUAGES, set(strings[text]["localizations"]))
                marks = sorted(re.findall(r"%(?:\d\$)?[@d]", text))
                for language in LANGUAGES:
                    said = strings[text]["localizations"][language]["stringUnit"]["value"]
                    plain = sorted(re.findall(r"%(?:\d\$)?[@d]", said))
                    self.assertEqual([m[-1] for m in plain], [m[-1] for m in marks], language)


if __name__ == "__main__":
    unittest.main()
