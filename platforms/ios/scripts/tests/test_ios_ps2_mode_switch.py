# test_ios_ps2_mode_switch.py — ARMSX2_PS2_MODE, and what a build without PS2 Mode leaves out
# SPDX-License-Identifier: GPL-3.0+

import re
import unittest

from ios_source import IOS_ROOT, SWIFT, block, read, swift, without_comments


def built(text, ps2_mode=True):
    """The lines of a Swift file which a build compiles."""
    kept, stack = [], []
    for line in without_comments(text).split("\n"):
        word = line.strip()
        if word.startswith("#if"):
            gate = re.fullmatch(r"#if (!?)ARMSX2_PS2_MODE", word)
            stack.append(ps2_mode != bool(gate[1]) if gate else None)
        elif word.startswith("#else") and stack[-1] is not None:
            stack[-1] = not stack[-1]
        elif word.startswith("#endif"):
            stack.pop()
        elif False not in stack:
            kept.append(line)
    return "\n".join(kept)


class TestPS2ModeSwitch(unittest.TestCase):
    def test_gate_reader(self):
        text = "a\n#if ARMSX2_PS2_MODE\nb\n#if os(iOS)\nc\n#endif\n#else\nd\n#endif\ne"
        self.assertEqual(built(text).split(), ["a", "b", "c", "e"])
        self.assertEqual(built(text, ps2_mode=False).split(), ["a", "d", "e"])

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

    def test_a_texture_pack_can_be_reported_and_hidden(self):
        page = block(read(swift("PS2Textures.swift")), "private func page(_ pack: TextureCatalogPack) -> [PS2Node] {")
        self.assertIn("ReportSheet.contact", page)
        self.assertIn("catalog.hide(pack)", page)

    def test_a_build_with_ffmpeg_shows_its_licence(self):
        cmake = read(IOS_ROOT / "CMakeLists.txt")
        linked = cmake[cmake.index("if(ARMSX2_HAVE_FFMPEG)"):]
        self.assertIn('"${ARMSX2_FFMPEG_LICENSE}"', linked[:linked.index("endif()")])
        view = built(read(swift("LicenseView.swift")))
        self.assertIn('name: "FFmpeg"', view)
        self.assertIn("+ ps2ModeLicenses", view)
        self.assertIn('forResource: "LGPL"', view)

    def test_the_button_stands_where_a_build_without_ps2_mode_has_the_layout_menu(self):
        toolbar = read(swift("GameLibraryToolbar.swift"))
        actions = block(read(swift("GameLibraryControllerFocus.swift")), "enum GameLibraryControllerToolbarAction")
        for ps2_mode, item in ((False, "layout"), (True, "ps2Mode")):
            bar = built(toolbar, ps2_mode)
            self.assertEqual(re.findall(r'ToolbarItem\(id: "menu\.(\w+)"', bar), ["gamesBrand", "import", item, "more"])
            self.assertEqual(re.findall(r"case (\w+) = \d", built(actions, ps2_mode)),
                             ["bootBIOS", "importGames", item, "more"])
            # The layout items are in one menu: their own, or More.
            more = bar[bar.index('"menu.more"'):bar.index("private var layoutItems")]
            self.assertEqual("layoutItems" in more, ps2_mode)
            self.assertEqual(len(re.findall(r"^\s*layoutItems$", bar, re.M)), 1)
            self.assertEqual(bar.count("PS2Mode.shared.enter()"), int(ps2_mode))


if __name__ == "__main__":
    unittest.main()
