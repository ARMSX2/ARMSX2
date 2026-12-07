"""The one Clear Glass switch keeps what the player chose with the old main toggle."""

import unittest

from ios_source import read, swift, without_comments


class ClearGlassUpgrade(unittest.TestCase):
    """Five switches became one. A player who had Clear Liquid Glass off must not get clear
    menus back."""

    def test_the_switch_loads_the_old_main_key(self):
        store = without_comments(read(swift("SettingsStoreAppearance.swift")))
        self.assertRegex(store, r'clearLiquidGlassUI = UserDefaults\.standard\.object\(\s*'
                                r'forKey: "ARMSX2iOSClearLiquidGlassUI"\s*\) as\? Bool \?\? true')

    def test_the_menus_follow_it(self):
        root = without_comments(read(swift("RootView.swift")))
        self.assertIn(".environment(\\.clearLiquidGlassUIEnabled, settings.appearance.clearLiquidGlassUI)", root)


if __name__ == "__main__":
    unittest.main()
