"""A skin's layout for a closed iPhone Duo is used there and nowhere else."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, read, swift

SKIN = SWIFT.parent / "assets/controller_skins/pearl_frost/manifest-v2.json"

DRIVER = """
import Foundation

@MainActor final class AppState { static let shared = AppState(); var hingePresent = false }

func width(_ skin: SkinManifestV2, _ device: SkinDevice, _ orientation: SkinOrientation) -> Double? {
    skin.bestRepresentation(for: SkinManifestQuery(device: device, screenClass: .edgeToEdge, orientation: orientation))?.representation.mappingSize?.width
}
func skin(_ devices: String) -> SkinManifestV2 { try! .decode(from: Data("{\\"representations\\": {\\(devices)}}".utf8)) }
func layout(_ orientation: String, _ width: Int) -> String { "\\"\\(orientation)\\": {\\"mappingSize\\": {\\"width\\": \\(width), \\"height\\": 1}}" }

let pearl = try! SkinManifestV2.decode(from: Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1])))
precondition(width(pearl, .iphoneDuo, .portrait) == 466 && width(pearl, .iphoneDuo, .landscape) == 678)
precondition(width(pearl, .iphone, .portrait) == 440 && width(pearl, .ipad, .portrait) == 820)

let phone = "\\"iphone\\": {\\"edgeToEdge\\": {\\(layout("portrait", 1)), \\(layout("landscape", 2))}}"
let old = skin(phone), half = skin(phone + ", \\"iphoneDuo\\": {\\"edgeToEdge\\": {\\(layout("portrait", 3))}}")
precondition(width(old, .iphoneDuo, .portrait) == 1 && width(old, .iphoneDuo, .landscape) == 2)
precondition(width(half, .iphoneDuo, .portrait) == 3 && width(half, .iphoneDuo, .landscape) == 2)
precondition(width(half, .iphone, .portrait) == 1)

precondition(SkinDevice.current(largeLayout: false) == .iphone && SkinDevice.current(largeLayout: true) == .ipad)
AppState.shared.hingePresent = true
precondition(SkinDevice.current(largeLayout: false) == .iphoneDuo && SkinDevice.current(largeLayout: true) == .ipad)
print("OK")
"""


class SkinDuoLayout(unittest.TestCase):
    def test_the_layout_each_screen_gets(self):
        with tempfile.TemporaryDirectory() as temp:
            build = Path(temp)
            (build / "main.swift").write_text(DRIVER)
            subprocess.run(["xcrun", "swiftc", "-swift-version", "6", str(swift("SkinManifestV2.swift")), str(build / "main.swift"), "-o", str(build / "checks")], check=True)
            ran = subprocess.run([str(build / "checks"), str(SKIN)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])

    def test_play_the_editor_and_emulation_only_agree(self):
        for name in ("GameScreenView.swift", "EmulationOnlyGameView.swift", "VirtualControllerView.swift", "PadEditorView.swift"):
            with self.subTest(file=name):
                self.assertIn("device: .current(largeLayout:", read(swift(name)))


if __name__ == "__main__":
    unittest.main()
