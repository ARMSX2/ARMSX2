"""L2 and R2 change the menu theme only when the player turns it on."""

import unittest

from ios_source import block, read, swift, without_comments


SETTINGS = swift("UIFrameRateSettings.swift")
ROUTER = swift("MenuControllerInputRouter+Shortcuts.swift")
APPEARANCE = swift("AppearanceSettingsView.swift")
INTERFACE = swift("AppearanceInterfaceSections.swift")


class ThemeTriggerSetting(unittest.TestCase):
    """Testers switched themes by accident, for example with the pad lying on a table."""

    def test_it_is_off_unless_saved_on(self):
        source = without_comments(read(SETTINGS))
        self.assertIn("changesThemeWithTriggers = defaults.object(forKey: Keys.themeTriggers) as? Bool ?? false", source)

    def test_the_triggers_check_it(self):
        trigger = block(without_comments(read(ROUTER)), "func updateThemePresetButton(")
        self.assertIn("UIFrameRateSettings.shared.changesThemeWithTriggers", trigger)

    def test_appearance_offers_it_to_the_pad(self):
        source = without_comments(read(APPEARANCE) + read(INTERFACE))
        self.assertIn("isOn: $frameRates.changesThemeWithTriggers", source)
        self.assertEqual(source.count('"settings.appearance.theme-triggers"'), 2)


class ThemeNameLeftEmpty(unittest.TestCase):
    """The keyboard is done after Start, so a cover that stayed for an empty name could not be closed."""

    def test_the_keyboard_closes_before_the_name_is_refused(self):
        save = block(read(swift("MenuThemePresetShortcutOverlay.swift")), "private func saveCustomTheme")
        self.assertLess(save.index("asksThemeName = false"), save.index("guard"))


if __name__ == "__main__":
    unittest.main()
