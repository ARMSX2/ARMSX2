# test_ios_ps2_mode_names.py — PS2 Mode's Custom names switch keeps the names it turns off
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT

CHECKS = r"""
import Foundation

/// In place of the Mac's own settings.
final class UserDefaults {
    nonisolated(unsafe) static let standard = UserDefaults()
    private var values: [String: Any] = [:]
    func object(forKey key: String) -> Any? { values[key] }
    func dictionary(forKey key: String) -> [String: Any]? { values[key] as? [String: Any] }
    func set(_ value: Any, forKey key: String) { values[key] = value }
}

@main struct Checks {
    @MainActor static func main() {
        let names = GameDisplayNameStore.shared
        func shown() -> String { names.displayName(for: "a.iso") }
        names.setDisplayName("Mine", for: "a.iso")
        precondition(shown() == "Mine")
        GameDisplayNameStore.showsCustomNames = false
        precondition(shown() == "a")
        // Rename opens with the given name all the same: leaving it as it is keeps it.
        precondition(names.givenName(for: "a.iso") == "Mine")
        names.setDisplayName(names.givenName(for: "a.iso")!, for: "a.iso")
        GameDisplayNameStore.showsCustomNames = true
        precondition(shown() == "Mine")
        names.setDisplayName("a", for: "a.iso")
        precondition(shown() == "a")
        print("OK")
    }
}
"""


class TestCustomNames(unittest.TestCase):
    def test_names(self):
        with tempfile.TemporaryDirectory() as folder:
            checks = Path(folder) / "Checks.swift"
            checks.write_text(CHECKS, encoding="utf-8")
            binary = Path(folder) / "ps2-names-checks"
            built = subprocess.run(["xcrun", "swiftc", "-D", "ARMSX2_PS2_MODE", "-swift-version", "6", "-parse-as-library", "-o", str(binary),
                                    str(SWIFT / "Library" / "GameDisplayNameStore.swift"), str(checks)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])


    def test_rename_starts_from_the_given_name(self):
        for file in ("Library/GameListView.swift", "PS2Mode/PS2Menus.swift"):
            self.assertIn("GameDisplayNameStore.shared.givenName(for: game.bootName) ?? game.displayName", (SWIFT / file).read_text(encoding="utf-8"), file)


if __name__ == "__main__":
    unittest.main()
