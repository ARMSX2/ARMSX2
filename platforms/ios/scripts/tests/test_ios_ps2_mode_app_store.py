# test_ios_ps2_mode_app_store.py — PS2 Mode in the App Store build, and what a build without it leaves out
# SPDX-License-Identifier: GPL-3.0+

import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from ios_source import IOS_ROOT, SWIFT, block, read, swift, without_comments

sys.path.insert(0, str(IOS_ROOT / "scripts"))
import app_store_strings  # noqa: E402


def built(text, ps2_mode=True, app_store=True):
    """The lines of a Swift file which a build compiles."""
    return app_store_strings.built(without_comments(text), {"ARMSX2_PS2_MODE": ps2_mode, "ARMSX2_APP_STORE": app_store})


class TestPS2ModeAppStore(unittest.TestCase):
    def test_gate_reader(self):
        text = "a\n#if ARMSX2_PS2_MODE\nb\n#if os(iOS)\nc\n#endif\n#if !ARMSX2_APP_STORE\nf\n#endif\n#else\nd\n#endif\ne"
        self.assertEqual(built(text).split(), ["a", "b", "c", "e"])
        self.assertEqual(built(text, app_store=False).split(), ["a", "b", "c", "f", "e"])
        self.assertEqual(built(text, ps2_mode=False).split(), ["a", "d", "e"])
        text = "#ifdef ARMSX2_APP_STORE\na\n#else\nb\n#endif\n#ifndef ARMSX2_APP_STORE\nc\n#elif X\nd\n#else\ne\n#endif"
        self.assertEqual(built(text).split(), ["a", "d", "e"])

    def test_sources_are_empty_without_ps2_mode(self):
        files = sorted((SWIFT / "PS2Mode").glob("*.swift"))
        self.assertGreater(len(files), 5)
        for path in files:
            self.assertEqual(built(read(path), ps2_mode=False).strip(), "", path.name)

    def test_nothing_else_names_a_ps2_mode_type_outside_the_gate(self):
        sources = "\n".join(read(p) for p in (SWIFT / "PS2Mode").glob("*.swift"))
        types = set(re.findall(r"^(?:@\w+ )*(?:final )?(?:class|struct|enum) (PS2\w+)", sources, re.M))
        self.assertIn("PS2Mode", types)
        named = re.compile(r"\b(%s)\b" % "|".join(sorted(types)))
        for path in SWIFT.rglob("*.swift"):
            self.assertIsNone(named.search(built(read(path), ps2_mode=False)), path.name)

    def test_the_app_store_build_loses_none_of_its_rows_and_hooks(self):
        for path in SWIFT.rglob("*.swift"):
            if "PS2Mode" not in path.parts:
                hooks = [re.findall(r"\bps2[A-Z]\w+|\bPS2(?:Mode|Option|InGame)\w*", built(read(path), app_store=on)) for on in (True, False)]
                self.assertEqual(*hooks, path.name)

    def test_the_app_store_build_has_no_release_notes_and_counts_no_icons(self):
        for path in (SWIFT / "PS2Mode").glob("*.swift"):
            self.assertNotIn("PS2News", built(read(path)), path.name)
        report = "private nonisolated static func report(_ hashes: [String]) async {"
        icons = read(swift("PS2OnlineIcons.swift"))
        self.assertEqual(block(built(icons), report).replace(report, "").strip(" \n}"), "")
        self.assertNotIn("counts downloads", built(read(swift("PS2Icons.swift"))))
        self.assertIn('"hit"', block(built(icons, app_store=False), report))

    def test_the_app_store_build_downloads_no_saves(self):
        self.assertEqual(built(read(swift("PS2SaveDatabase.swift"))).strip(), "")
        for path in SWIFT.rglob("*.swift"):
            self.assertNotIn("PS2SaveDatabase", built(read(path)), path.name)

    def test_a_texture_pack_can_be_reported_and_hidden(self):
        page = block(read(swift("PS2Textures.swift")), "private func page(_ pack: TextureCatalogPack) -> [PS2Node] {")
        self.assertIn("ReportSheet.contact", page)
        self.assertIn("catalog.hide(pack)", page)

    def test_every_build_with_ffmpeg_shows_its_licence(self):
        cmake = read(IOS_ROOT / "CMakeLists.txt")
        linked = cmake[cmake.index("if(ARMSX2_HAVE_FFMPEG)"):]
        self.assertIn('"${ARMSX2_FFMPEG_LICENSE}"', linked[:linked.index("endif()")])
        for app_store in (True, False):
            view = built(read(swift("LicenseView.swift")), app_store=app_store)
            self.assertIn('name: "FFmpeg"', view)
            self.assertIn("+ ps2ModeLicenses", view)
            self.assertIn('forResource: "LGPL"', view)

    def test_the_button_stands_where_a_build_without_ps2_mode_has_the_layout_menu(self):
        toolbar = read(swift("GameLibraryToolbar.swift"))
        actions = block(read(swift("GameLibraryControllerFocus.swift")), "enum GameLibraryControllerToolbarAction")
        for app_store in (True, False):
            for ps2_mode, item in ((False, "layout"), (True, "ps2Mode")):
                bar = built(toolbar, ps2_mode, app_store)
                self.assertEqual(re.findall(r'ToolbarItem\(id: "menu\.(\w+)"', bar), ["gamesBrand", "import", item, "more"])
                self.assertEqual(re.findall(r"case (\w+) = \d", built(actions, ps2_mode, app_store)),
                                 ["bootBIOS", "importGames", item, "more"])
                # The layout items are in one menu: their own, or More.
                more = bar[bar.index('"menu.more"'):bar.index("private var layoutItems")]
                self.assertEqual("layoutItems" in more, ps2_mode)
                self.assertEqual(len(re.findall(r"^\s*layoutItems$", bar, re.M)), 1)
                self.assertEqual(bar.count("PS2Mode.shared.enter()"), int(ps2_mode))

    def test_the_app_store_build_has_no_tip_link(self):
        for path in SWIFT.rglob("*.swift"):
            self.assertNotRegex(built(read(path)), r'"Tip the creator|"tip"', path.name)
        for name in ("PS2Textures.swift", "TextureBrowserView.swift", "TexturePackPage.swift"):
            self.assertIn("Tip the creator", built(read(swift(name)), app_store=False), name)

    def test_the_app_store_catalogue_only_loses_texts_of_code_it_leaves_out(self):
        source = SWIFT.parent / "assets/resources/Localizable.xcstrings"
        before = json.loads(read(source))
        for ps2_mode in (True, False):
            with tempfile.TemporaryDirectory() as folder:
                output = Path(folder) / "Localizable.xcstrings"
                subprocess.run([sys.executable, SWIFT.parent / "scripts/app_store_strings.py", source, output,
                                *["--ps2-mode"] * ps2_mode], check=True)
                after = json.loads(read(output))
            left_out = before["strings"].keys() - after["strings"].keys()
            self.assertLessEqual({"Tip the creator ↗", "JIT Script", "JIT Status", "No JIT", "IOP", "From the Apollo Save Database."}, left_out)
            self.assertEqual([key for key in after["strings"] if "JIT is" in key], [])
            for key in ("PS2 Mode", "Leave the Browser?"):
                self.assertEqual(key in left_out, not ps2_mode)
            rest = "".join(built(read(path), ps2_mode) for path in SWIFT.rglob("*.swift"))
            self.assertEqual([key for key in left_out if (ps2_mode or "PS2 Mode" not in key) and f'"{key}"' in rest], [])
            self.assertEqual(before | {"strings": {}}, after | {"strings": {}})
            self.assertTrue(all(before["strings"][key] == value for key, value in after["strings"].items()))


if __name__ == "__main__":
    unittest.main()
