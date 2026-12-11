"""A per-game setting lives in three places: the Swift table that writes it, the native
list that Reset All and the library mark use, and the code that loads the game's file.

No compiler compares them. A key missing from the list survives Reset All, and a key that
is never loaded shows as Same and gets overwritten.
"""

import re
import unittest

from ios_source import BRIDGE_DIR, at, read, store_text, swift, without_comments


TABLE = swift("PerGameOverrideTable.swift")
SAVER = BRIDGE_DIR / "ARMSX2Bridge+GameSettingsSave.mm"
LOADER = BRIDGE_DIR / "ARMSX2Bridge+GameSettings.mm"

# Written or cleared next to the key that is loaded. PerGameShaderSelection loads the shader keys.
COMPANIONS = {
    ("EmuCore/CPU", "UseArm64Dynarec"),
    ("ARMSX2iOS/PerGame", "ManualMTVU"),
    ("ARMSX2iOS/PerGame", "ManualMTVUVersion"),
    ("EmuCore/Speedhacks", "vuThread"),
    ("EmuCore/CPU/Recompiler", "vu1Overflow"),
    ("EmuCore/CPU/Recompiler", "vu1ExtraOverflow"),
    ("EmuCore/CPU/Recompiler", "vu1SignOverflow"),
    ("EmuCore/GS", "ShaderChainEnabled"),
}


def table_keys():
    return set(re.findall(r'"([\w/]+)", "([\w.]+)"', without_comments(read(TABLE))))


def fix_keys():
    source = store_text()
    start = at(source, "static let gameFixOptions", "the game fixes")
    return {("EmuCore/Gamefixes", key)
            for key in re.findall(r'key: "(\w+)"', source[start:source.index("\n    ]", start)])}


def native_list(name):
    source = read(SAVER)
    start = at(source, name + "[] = {", "the native key list")
    return set(re.findall(r'\{"([^"]+)", "([^"]+)"\}', source[start:source.index("\n};", start)]))


def loaded_keys():
    return set(re.findall(r'"([^"\n]+)",\s*"([^"\n]+)"', read(LOADER)))


class PerGameSettingsKeys(unittest.TestCase):
    def test_the_keys_were_actually_found(self):
        # The checks below all pass on an empty set, so count the keys first.
        self.assertGreater(len(table_keys()), 70)
        self.assertEqual(len(fix_keys()), 16)

    def test_reset_all_knows_every_key_a_row_writes(self):
        known = native_list("kARMSX2PerGameSettingKeys") | native_list("kARMSX2PerGameResetOnlyKeys")
        self.assertEqual((table_keys() | fix_keys()) - known, set())

    def test_every_key_a_row_writes_is_loaded(self):
        self.assertEqual(table_keys() - COMPANIONS - loaded_keys(), set())


if __name__ == "__main__":
    unittest.main()
