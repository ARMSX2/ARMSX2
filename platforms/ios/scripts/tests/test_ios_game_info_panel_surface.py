"""Game Info and the Disc Path picker draw the same glass surface as the library's other panels."""

import unittest

from ios_source import block, read, swift, without_comments


PANELS = swift("GameLibraryPanels.swift")


class GameInfoPanelSurface(unittest.TestCase):
    """Both used to be system sheets. Moved into the library's floating panel, their Forms kept
    the opaque system background, so testers saw a black screen with a large title."""

    def test_each_panel_hides_the_form_background_and_draws_glass(self):
        source = without_comments(read(PANELS))
        for name in ("struct GameInfoPanel", "struct DiscLinkPicker"):
            with self.subTest(panel=name):
                body = block(source, name)
                self.assertIn(".scrollContentBackground(.hidden)", body)
                self.assertIn(".navigationBarTitleDisplayMode(.inline)", body)
                self.assertIn(".overlayPanelSurface()", body)

    def test_the_panel_surface_is_glass_and_solid_when_asked(self):
        body = block(without_comments(read(swift("OverlayDesignSystem.swift"))), "struct OverlayPanelSurface")
        self.assertIn(".glassSurface(clear: clear,", body)
        self.assertIn("reduceTransparency || colorSchemeContrast == .increased", body)

    def test_the_dark_layer_is_off_until_a_player_wants_it(self):
        body = block(without_comments(read(swift("OverlayDesignSystem.swift"))), "struct OverlayPanelSurface")
        self.assertIn("isDark = SettingsStore.shared.appearance.darkGameMenus", body)
        self.assertIn('darkGameMenus = UserDefaults.standard.bool(forKey: "ARMSX2iOSDarkGameMenus")',
                      read(swift("SettingsStoreAppearance.swift")))
        page = read(swift("AppearanceSettingsView.swift")) + read(swift("AppearanceInterfaceSections.swift"))
        self.assertEqual(page.count('"settings.appearance.dark-game-menus"'), 2)


if __name__ == "__main__":
    unittest.main()
