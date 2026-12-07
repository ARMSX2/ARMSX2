"""The Settings list starts at the top, with no blank clearance row."""

import unittest

from ios_source import read, swift, without_comments


SETTINGS = swift("SettingsRootView.swift")


class SettingsLandscapeTop(unittest.TestCase):
    """Testers saw the Settings options start a third of the way down in landscape, and at the
    bottom when they came in from the tab bar: a 96 pt blank first row, there to give focus room
    below the title, took a quarter of a landscape phone's height."""

    def test_the_list_has_no_clearance_row(self):
        self.assertNotIn("FocusClearance", without_comments(read(SETTINGS)))


if __name__ == "__main__":
    unittest.main()
