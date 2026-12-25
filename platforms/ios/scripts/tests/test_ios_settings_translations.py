# test_ios_settings_translations.py — every settings text has all languages, every settings row an info text
# SPDX-License-Identifier: GPL-3.0+

import unittest

import settings_texts

# Rows that explain themselves or open their own explanation.
ROWS_WITHOUT_INFO = {
    ("Controls/PadCustomButtonEditor.swift", "Delete Button"),
    ("Controls/PadCustomButtonEditor.swift", "Hold"),
    ("Controls/PadCustomButtonEditor.swift", "Longest Pause"),
    ("Controls/PadCustomButtonEditor.swift", "Number of Presses"),
    ("Controls/PadCustomButtonEditor.swift", "Tap"),
    ("Controls/PadCustomButtonEditor.swift", "Tap, Then Hold"),
    ("Controls/PadCustomButtonEditor.swift", "When to Fire"),
    ("Controls/PadMacroEditor.swift", "Delete Macro"),
    ("Controls/PadMacroEditor.swift", "Export Macro"),
    ("Controls/PadMacroStudio.swift", "Delete All Macros"),
    ("Controls/PadMacroStudio.swift", "Export All Macros"),
    ("Controls/PadMacroStudio.swift", "Import Macros"),
    ("Controls/PadMacroStudio.swift", "New Macro"),
    ("Settings/AppIconSettingsView.swift", "Delete Logo"),
    ("Settings/DiscordSettingsView.swift", "Cancel"),
    ("Settings/MemoryCardBackupsView.swift", "Back Up Now"),
    ("Settings/MenuSoundsSettingsView.swift", "Remove Audio Pack"),
    ("Settings/RetroAchievementsSettingsView.swift", "Why is RetroAchievements unavailable?"),
}

# Row kinds that never get an info button; every other row kind is checked by rows_without_info.
ROW_KINDS_WITHOUT_INFO = {
    "PerGameButton": "a button whose title says what it does",
    "SettingsLink": "opens a page or a website",
    "SettingsLabel": "a label or a picked item, not a setting",
    "colourPicker": "a colour, shown by its swatch",
    "optionalRolePalettePicker": "a colour, shown by its swatch",
    "particleSlider": "background art slider",
    "controlSlider": "background art slider",
    "controlToggle": "background art switch",
    "ShaderParameterRow": "named by the downloaded shader file",
}

# Read the same in every language: acronyms, PS2 parts and buttons, product names, and the
# names of themes, skins and palettes, which stay English.
SAME_IN_EVERY_LANGUAGE = {
    "60 FPS", "AA1", "ARM64 JIT", "BIOS", "CPU", "DNS", "DNS1", "DNS2", "FPS", "FXAA", "IOP", "JIT",
    "OK", "PS2", "PS2 HDD", "VU0", "VU1", "P½",
    "Fastmem", "Skipdraw", "Multitap", "Smoothstep", "MetalFX Spatial", "Discord",
    "Bob (BFF)", "Bob (TFF)", "Weave (BFF)", "Weave (TFF)",
    "SEL", "START", "Select", "Start", "Guide / PS", "LT / L2", "RT / R2",
    "Xbox", "MGS 3", "RetroArch Slang Shaders", "Lottes CRT", "UltraWidescreen / NaturalVision",
    "ARMSX2 Refresh Legacy", "Aqua Web", "Black DS", "Black Noir", "Blood Dragon", "Bubblegum Tech", "DORFic",
    "Dark Aero", "Dark Aero Orbit", "Frutiger Aero", "Frutiger Eco", "Frutiger Metro",
    "Heny Blue", "Liquid Glass", "Metro Night", "Pearl Frost", "Pearl Pulse", "Skeuomorphic Aqua", "Spatial Retro", "Spatial Retro Grid",
    "Synthwave", "Technozen", "Vector Bloom", "Vectorbloom", "White DS", "Y2K Chrome",
}

# Words a language spells the same as English: {text: "languages"}.
SAME_IN_SOME_LANGUAGES = {
    "Auto": "de es fr it pt", "Auto 4:3/3:2": "de es fr it pt", "Bloom": "de es fr it pt", "Cyan": "de fr", "Orange": "de fr",
    "Extra": "de es fr it pt", "Hack": "de es fr it pt", "Plasma": "de es fr it pt", "Sakura": "de es fr it pt",
    "Save States": "de", "Skin": "de es fr it pt", "%d min": "es fr it pt", "App": "de es it pt", "Audio": "de es fr it",
    "Aurora": "de es it pt", "Chevron": "es fr it pt", "Logo": "de fr it pt", "Normal": "de es fr pt",
    "Online / Ethernet": "de es it pt", "Skins": "de es fr pt", "Software": "de es it pt",
    "%1$@ · Slot %2$d": "de it pt", "Dithering": "de it pt", "Gameplay": "de fr it", "Layout": "de it pt",
    "Layout %d": "de it pt", "Neon": "de it pt", "Patch": "de it pt", "Scanline": "de fr it",
    "Shaders": "es fr pt", "Slot %d": "de it pt", "Slot 1": "de it pt", "Slot 2": "de it pt",
    "Speedhacks": "de es pt", "Touchpad": "de it pt", "Universal": "de es pt", "Volume": "fr it pt",
    "Widescreen": "es it pt", "Backups": "de pt", "Cheat": "de pt", "Cheats": "de pt", "Client": "de fr it", "Compression": "fr", "Eclipse": "es pt",
    "Experimental": "es pt", "Feedback": "de it", "Fix": "de it", "Focus": "fr it", "Image": "de fr",
    "Layouts…": "de pt", "Linear": "de pt", "Manual": "es pt", "Material": "de es pt", "Minimal": "de fr", "Navigation": "de fr",
    "Normal / Vertex": "de fr", "Optimal": "de fr", "Overlay": "de it", "Overlay (OSD)": "de it",
    "Menu": "fr it pt", "Messages": "fr", "Patches": "de pt", "Pause": "de fr", "Points": "fr", "Position": "de fr", "Preset": "es it", "Renderer": "de it",
    "Rich Presence": "de it", "Simple": "es fr", "Slots 1–8": "de pt", "Status": "de pt",
    "Time Stretch": "es pt", "Version": "de fr", "Video": "de it", "Zone": "de fr", "Account": "it", "Achievements": "de",
    "Adapter": "de", "Anticipation": "fr", "Boot": "pt", "CPU & Speedhacks": "de", "Cheats & Hacks": "de",
    "Cheats & Patches": "de", "Patches & Cheats": "de", "D-pad": "pt", "Database": "it", "Detail": "de",
    "Dispersion": "fr", "Drift": "de", "Emulator": "de", "General": "es", "Gold": "de", "Gyroscope": "fr",
    "Hostname": "de", "Interpreter": "de", "Legacy": "it", "Metal (Hardware)": "de", "Modes": "fr",
    "Multicolour": "es", "Name": "de", "Notifications": "fr", "Obsidian": "de", "Offset X": "it",
    "Offset Y": "it", "Offset Z": "it", "Options": "fr", "Options / Start": "fr", "Orbs": "de", "Orientation": "fr",
    "Password": "it", "Performance": "fr", "Performance (50%)": "fr", "Perturbation": "fr",
    "Port 1 + Port 2 Multitap": "de", "Royal": "fr", "Session": "fr", "Sessions": "fr", "Tension": "fr", "Triangle": "fr",
    "Ultraviolet": "fr", "Y / Triangle": "fr",
    # RetroAchievements words: Hardcore and a bonus "Set" keep their English names.
    "Hardcore": "de es fr it pt", "Set": "de it",
    # Texture packs are "packs" in French, and "Port" and "Serial" are the usual game words.
    "%@ packs": "fr", "1 pack": "fr", "Source ↗": "fr", "Port": "it", "Serial": "es pt",
    # zh-Hans keeps the word Hack in fix names, as in "OPH 标志 Hack".
    "GIF FIFO Hack": "zh-Hans", "Goemon TLB Hack": "zh-Hans", "I-Bit Hack": "zh-Hans", "VU Add-Sub Hack": "zh-Hans",
}


def gaps(found=None, strings=None):
    return settings_texts.missing_languages(found, strings, SAME_IN_EVERY_LANGUAGE, SAME_IN_SOME_LANGUAGES)


class TestSettingsTranslations(unittest.TestCase):
    def test_finder_sees_the_settings(self):
        found = settings_texts.texts()
        self.assertGreater(len(found), 1500)
        for text in ("Opacity", "Default VPad Layout", "Hide Virtual Pad When Controller Is Connected"):
            self.assertIn(text, found)

    def test_every_settings_text_has_every_language(self):
        found = settings_texts.texts()
        lines = ["%r lacks %s (%s)" % (s, ", ".join(l), found[s][0]) for s, l in sorted(gaps(found).items())]
        self.assertEqual(lines, [], "add these to Localizable.xcstrings:\n" + "\n".join(lines[:50]))

    def test_a_missing_language_is_caught(self):
        found = {"Opacity": ["x.swift"], "FXAA": ["x.swift"]}
        strings = {"Opacity": {"localizations": {lang: {"stringUnit": {"value": "v"}}
                                                 for lang in settings_texts.LANGUAGES if lang != "de"}}}
        self.assertEqual(gaps(found, strings), {"Opacity": ["de"]})

    def test_a_copied_english_word_is_caught(self):
        found = {"Fill": ["x.swift"], "Audio": ["x.swift"], "Heny Blue": ["x.swift"]}
        strings = {s: {"localizations": {lang: {"stringUnit": {"value": s}} for lang in settings_texts.LANGUAGES}}
                   for s in found}
        self.assertEqual(gaps(found, strings), {"Fill": list(settings_texts.LANGUAGES),
                                                "Audio": ["ar", "ckb", "ja", "ko", "pt", "zh-Hans"]})

    def test_same_language_lists_are_still_used(self):
        found = settings_texts.texts()
        self.assertEqual(sorted((SAME_IN_EVERY_LANGUAGE | set(SAME_IN_SOME_LANGUAGES)) - set(found)), [])

    def test_translations_keep_the_placeholders(self):
        self.assertEqual(settings_texts.placeholder_mismatches(), [])

    def test_a_row_without_info_is_caught(self):
        source = 'SettingsToggle("Opacity", id: "x", isOn: $a, default: true)\n' \
                 'SettingsToggle("Opacity", id: "y", isOn: $a, info: "Why.", default: true)\n' \
                 'NumberRow(.padOpacity, value: $a, settings: s)\n    .settingsRow("z", info: "Why.")\n' \
                 'SettingsToggle("Zzz Nil", id: "n", isOn: $a, info: nil, default: true)\n' \
                 'dumpToggle("Zzz Dump", id: "d", \\.a, default: false)\n' \
                 'PerGameToggle("Zzz Per Game", id: "p", isOn: $a)\n'
        self.assertEqual(settings_texts.rows_without_info({"x.swift": source}),
                         [("x.swift", "Opacity"), ("x.swift", "Zzz Nil"), ("x.swift", "Zzz Dump"),
                          ("x.swift", "Zzz Per Game")])

    def test_row_kinds_without_info_are_named_and_used(self):
        source = "\n".join(p.read_text() for p in settings_texts.scope_files())
        for kind in ROW_KINDS_WITHOUT_INFO:
            self.assertIsNone(settings_texts.INFO_ROWS.match(kind + "("), kind)
            self.assertIn(kind + "(", source, "drop %s: no row uses it any more" % kind)

    def test_every_settings_row_has_info(self):
        gaps = set(settings_texts.rows_without_info()) - ROWS_WITHOUT_INFO
        self.assertEqual(sorted(gaps), [], "give these rows an info: text or a SettingsHelp entry")

    def test_known_exceptions_still_exist(self):
        found = set(settings_texts.rows_without_info())
        self.assertEqual(ROWS_WITHOUT_INFO - found, set(), "drop exceptions that no longer apply")


if __name__ == "__main__":
    unittest.main()
