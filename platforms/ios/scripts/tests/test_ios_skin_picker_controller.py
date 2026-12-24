"""The skin picker keeps its layout switch when the skin changes, and a controller reaches all of it."""

import unittest

from ios_source import block, read, swift, without_comments


class SkinPickerController(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.source = without_comments(read(swift("SkinPickerPanel.swift")))

    def test_changing_skin_leaves_the_layout_switch_alone(self):
        self.assertNotIn("setsLayout", block(self.source, "private func tile("))

    def test_every_control_has_a_controller_target(self):
        self.assertIn("controllerAccessibilityToggleTarget(", block(self.source, "private func toggle("))
        for part in ("private func button(", "private func tile("):
            with self.subTest(part=part):
                self.assertIn("controllerAccessibilityActionTarget(", block(self.source, part))

    def test_the_library_and_the_game_share_it(self):
        for name in ("RuntimeControllerSkinPicker.swift", "GameLibraryCoverContents.swift"):
            with self.subTest(name=name):
                self.assertIn("SkinPickerPanel(", read(swift(name)))


if __name__ == "__main__":
    unittest.main()
