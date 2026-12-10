# test_ios_settings_translations.py — every settings text has all languages, every settings row an info text
# SPDX-License-Identifier: GPL-3.0+

import unittest

import settings_texts

# Rows that explain themselves or open their own explanation.
ROWS_WITHOUT_INFO = {
    ("Settings/RetroAchievementsSettingsView.swift", "Why is RetroAchievements unavailable?"),
}


class TestSettingsTranslations(unittest.TestCase):
    def test_finder_sees_the_settings(self):
        found = settings_texts.texts()
        self.assertGreater(len(found), 1500)
        for text in ("Opacity", "Default VPad Layout", "Hide Virtual Pad When Controller Is Connected"):
            self.assertIn(text, found)

    def test_every_settings_text_has_every_language(self):
        found = settings_texts.texts()
        gaps = settings_texts.missing_languages(found)
        lines = ["%r lacks %s (%s)" % (s, ", ".join(l), found[s][0]) for s, l in sorted(gaps.items())]
        self.assertEqual(lines, [], "add these to Localizable.xcstrings:\n" + "\n".join(lines[:50]))

    def test_a_missing_language_is_caught(self):
        found = {"Opacity": ["x.swift"], "MTVU": ["x.swift"]}
        strings = {"Opacity": {"localizations": {lang: {"stringUnit": {"value": "v"}}
                                                 for lang in settings_texts.LANGUAGES if lang != "de"}}}
        self.assertEqual(settings_texts.missing_languages(found, strings), {"Opacity": ["de"]})

    def test_translations_keep_the_placeholders(self):
        self.assertEqual(settings_texts.placeholder_mismatches(), [])

    def test_a_row_without_info_is_caught(self):
        source = 'SettingsToggle("Opacity", id: "x", isOn: $a, default: true)\n' \
                 'SettingsToggle("Opacity", id: "y", isOn: $a, info: "Why.", default: true)\n' \
                 'NumberRow(.padOpacity, value: $a, settings: s)\n    .settingsRow("z", info: "Why.")\n'
        self.assertEqual(settings_texts.rows_without_info({"x.swift": source}), [("x.swift", "Opacity")])

    def test_every_settings_row_has_info(self):
        gaps = set(settings_texts.rows_without_info()) - ROWS_WITHOUT_INFO
        self.assertEqual(sorted(gaps), [], "give these rows an info: text or a SettingsHelp entry")

    def test_known_exceptions_still_exist(self):
        found = set(settings_texts.rows_without_info())
        self.assertEqual(ROWS_WITHOUT_INFO - found, set(), "drop exceptions that no longer apply")


if __name__ == "__main__":
    unittest.main()
