# test_ios_ps2_mode_settings.py — PS2 Mode lists every settings pane and row
# SPDX-License-Identifier: GPL-3.0+

import re
import unittest

from ios_source import SWIFT, block, read, swift, without_comments

ENTRY = re.compile(r'\.init\(\s*"[^"]+",\s*\.(\w+),|SettingsSearchEntry\(\s*"[^"]+",\s*\.(\w+),')


class TestPS2ModeSettings(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.host = read(swift("PS2SettingsHost.swift"))
        cls.pane = read(swift("SettingsPane.swift"))
        cls.links = "\n".join(
            without_comments(read(path)) for folder in ("Settings", "Controls", "Appearance")
            for path in (SWIFT / folder).rglob("*.swift")
        )

    def root_panes(self):
        groups = self.pane[self.pane.index("static let rootGroups"):self.pane.index("static var rootCases")]
        return set(re.findall(r"\.(\w+)", groups)) & self.panes()

    def panes(self):
        return set(re.findall(r"^    case (\w+)$", self.pane, re.M))

    def test_every_pane_is_opened_by_a_list(self):
        # A pane is in the root list, or a row of another pane links to it.
        linked = set(re.findall(r"SettingsLink\(\s*\.(\w+)|linkedPaneRow\(\s*\.(\w+)|onOpenPane\(\.(\w+)\)", self.links))
        linked = {name for found in linked for name in found if name}
        # In PS2 Mode the row that opens this page is itself the list of skins.
        self.assertIn(".ps2Choice(", block(read(swift("VirtualPadSettingsView.swift")), "private struct VirtualPadSkinRow"))
        linked.add("virtualPadButtonSkin")
        self.assertGreater(len(self.panes()), 30)
        self.assertEqual(self.panes() - self.root_panes() - linked, set())

    def test_every_searched_pane_exists(self):
        named = set()
        for path in SWIFT.rglob("SettingsSearch+*.swift"):
            named |= {a or b for a, b in ENTRY.findall(read(path))}
        self.assertGreater(len(named), 20)
        self.assertEqual(named - self.panes(), set())

    def test_the_central_rows_hand_themselves_over(self):
        rows = read(swift("SettingsRows.swift"))
        for view in ("struct SettingsToggle", "struct SettingsPicker", "struct SettingsButton", "struct SettingsLink"):
            self.assertIn(".ps2Details(", block(rows, view), view)
        self.assertIn("PS2SettingsHost.kind(pane, at: row", block(rows, "struct SettingsLink"))
        self.assertIn(".ps2Line(", block(rows, "struct SettingsLabel"))
        self.assertIn(".ps2Row(", read(swift("NumberRow.swift")))
        form = read(swift("SettingsForm.swift"))
        self.assertIn(".ps2Line(", block(form, "struct SettingsGroupTitle"))
        self.assertIn(".ps2Line(", block(form, "struct SettingsNote"))
        target = read(swift("ControllerAccessibilityExplicitTargetModifier.swift"))
        self.assertIn(".ps2Target(", block(target, "private struct ControllerAccessibilityExplicitTargetModifier"))
        self.assertIn(".ps2Toggle(", block(target, "func controllerAccessibilityToggleTarget"))
        picker = read(swift("ControllerAccessibilityOptionsPickerModifier.swift"))
        self.assertIn(".ps2Choice(", block(picker, "private struct ControllerAccessibilityOptionsPickerModifier"))

    def test_a_collected_form_makes_every_row(self):
        body = block(read(swift("SettingsForm.swift")), "var body: some View")
        collected = body[body.index("if ps2Collector != nil"):body.index("} else {")]
        self.assertIn("VStack(", collected)
        self.assertNotIn("Form(", collected)
        self.assertNotIn("Lazy", collected)

    def test_rows_stay_as_they_are_outside_ps2_mode(self):
        rows = read(swift("PS2SettingsRows.swift"))
        for view in ("PS2RowModifier", "PS2RowDetailsModifier"):
            body = block(block(rows, "private struct %s" % view), "func body")
            self.assertRegex(body, r"\} else \{\s*content\s*\}", view)
        # A sheet opened by a collected pane is on screen, so it is laid out as the app does.
        self.assertIn("isPresented ? nil", rows)

    def test_the_hidden_panes_are_out_of_reach(self):
        for needed in (".opacity(0)", ".allowsHitTesting(false)", ".accessibilityHidden(true)"):
            self.assertIn(needed, self.host)

    def test_panes_without_a_form_open_as_the_app_shows_them(self):
        screens = set(re.findall(r"\.(\w+)", re.search(r"let screens: Set<SettingsPane> = \[(.*?)\]", self.host).group(1)))
        destination = read(swift("SettingsDestination.swift"))
        for pane, view in re.findall(r"case \.(?!none)(\w+):\s*(\w+)[ ({]", destination):
            found = [p for p in SWIFT.rglob("*.swift") if re.search(r"struct %s\b" % view, read(p))]
            self.assertEqual(len(found), 1, view)
            if "SettingsForm(" not in read(found[0]):
                self.assertIn(pane, screens, view)


if __name__ == "__main__":
    unittest.main()
