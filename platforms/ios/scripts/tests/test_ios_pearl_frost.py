"""Pearl Frost, the built-in skin that brings its own layouts, is complete."""

import json
import unittest
from pathlib import Path

IOS = Path(__file__).resolve().parents[2]
SKIN = IOS / "assets/controller_skins/pearl_frost"
BUTTONS = {"cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "start", "select"}


def strings(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, (dict, list)):
        for item in value.values() if isinstance(value, dict) else value:
            yield from strings(item)


class PearlFrostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = json.loads((SKIN / "manifest-v2.json").read_text())

    def test_the_folder_holds_what_the_manifest_names_and_nothing_else(self):
        named = {s for s in strings(self.manifest) if s.startswith("assets/")}
        files = {p.relative_to(SKIN).as_posix() for p in SKIN.rglob("*") if p.is_file()}
        self.assertEqual(files, named | {"manifest-v2.json", "skin_landscape.webp"})

    def test_every_layout_has_all_controls_inside_it(self):
        for device in ("iphone", "iphoneDuo", "ipad"):
            for orientation in ("portrait", "landscape"):
                with self.subTest(device=device, orientation=orientation):
                    layout = self.manifest["representations"][device]["edgeToEdge"][orientation]
                    size, controls = layout["mappingSize"], layout["controls"]
                    kinds = [c["kind"] for c in controls]
                    self.assertEqual("topAssets" in layout, orientation == "portrait")
                    self.assertEqual({c["inputs"][0] for c in controls if c["kind"] == "button"}, BUTTONS)
                    self.assertEqual((kinds.count("dpad"), kinds.count("thumbstick")), (1, 2))
                    self.assertEqual([c["action"] for c in controls if c["kind"] == "function"], ["pauseResume"])
                    for frame in [layout["screen"]] + [c["frame"] for c in controls]:
                        self.assertGreaterEqual(min(frame["x"], frame["y"]), 0)
                        self.assertLessEqual(frame["x"] + frame["width"], size["width"])
                        self.assertLessEqual(frame["y"] + frame["height"], size["height"])

    def test_the_app_ships_and_lists_it(self):
        cmake = (IOS / "CMakeLists.txt").read_text()
        for kind in ("webp", "json"):
            self.assertIn(f"assets/controller_skins/*.{kind}", cmake)
        skins = (IOS / "Swift/Controls/VirtualPadSkin.swift").read_text()
        self.assertIn('return "pearl_frost"', skins)
        store = (IOS / "Swift/Controls/VPadSkinLibraryStore.swift").read_text()
        self.assertIn("manifestVersion: skin == .pearlFrost ? 2 : nil", store)


if __name__ == "__main__":
    unittest.main()
