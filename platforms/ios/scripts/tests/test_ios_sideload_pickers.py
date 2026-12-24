"""An app signed under another app ID gets files only as copies, and says so before it asks for a folder."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, read, swift, without_comments

DRIVER = """
for (appID, other, folders) in [
    ("TEAM123456.com.armsx2.ios", nil, true),
    ("TEAM123456.com.signer.app42", "com.signer.app42", false),
    ("TEAM123456.com.armsx2", "com.armsx2", false),
    ("TEAM123456.*", "*", true),
    ("TEAM123456.com.armsx2.*", "com.armsx2.*", true),
    ("TEAM123456.com.signer.*", "com.signer.*", false),
    ("noprefix", nil, true),
] as [(String, String?, Bool)] {
    let found = AppSignature.otherID(appID: appID, bundleID: "com.armsx2.ios")
    if found != other { print(appID, found ?? "same") }
    if (found.map { AppSignature.covers($0, bundleID: "com.armsx2.ios") } ?? true) != folders { print(appID, "folders") }
}
"""


class SideloadPickers(unittest.TestCase):
    def test_which_ids_match(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(swift("AppSignature.swift")), str(build / "main.swift"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")

    def test_every_picker_can_fall_back_to_a_copy(self):
        for path in SWIFT.rglob("*.swift"):
            self.assertNotIn(".fileImporter(", without_comments(read(path)), "%s opens in place only" % path.name)

    def test_a_folder_is_never_asked_for_as_a_copy(self):
        for path in SWIFT.rglob("*.swift"):
            for call in re.findall(r"ImportDocumentPicker\(\s*allowedContentTypes: \[\.folder.*?\) \{", read(path), re.S):
                self.assertIn("neverCopies: true", call, path.name)

    def test_a_folder_or_external_game_asks_first(self):
        for name, needle in (
            ("StorageSettingsView.swift", "showExternalGameFilePicker = true"),
            ("StorageSettingsView.swift", "showExternalFolderPicker = true"),
            ("ImportFolderGroup.swift", "isPickingFolder = true"),
            ("ShaderChainSection.swift", "ShaderPackPickerSource(isFolder: true)"),
        ):
            lines = [line for line in read(swift(name)).splitlines() if needle in line]
            self.assertEqual(len(lines), 1, needle)
            self.assertIn("askInPlace(", lines[0], needle)


if __name__ == "__main__":
    unittest.main()
