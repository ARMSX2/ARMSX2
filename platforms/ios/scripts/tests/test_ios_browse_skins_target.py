"""Browse Skins on the Virtual Pad page is a controller target like the rows around it."""

import unittest

from ios_source import read, swift, without_comments


VIRTUAL_PAD = swift("VirtualPadSettingsView.swift")
CUSTOM_SKIN = swift("VirtualPadCustomSkinSection.swift")


class BrowseSkinsIsATarget(unittest.TestCase):
    """The link only named a target for the automatic button style, which a NavigationLink
    in a Form never uses, so Down stopped at Import Skin and the rest of the page was
    out of reach."""

    @classmethod
    def setUpClass(cls):
        cls.page = without_comments(read(VIRTUAL_PAD) + read(CUSTOM_SKIN))

    def test_the_link_is_the_shared_row_with_its_own_target(self):
        self.assertIn("SettingsLink(.skinBrowser", self.page)
        self.assertNotIn('.controllerAccessibilityTargetID(settings.localized("Browse Skins"))', self.page)


if __name__ == "__main__":
    unittest.main()
