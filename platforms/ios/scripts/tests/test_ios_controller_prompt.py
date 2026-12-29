"""App dialogs go through RootView's prompt window, which a controller can answer."""

import re
import unittest

from ios_source import SWIFT, block, read, swift, without_comments

# Still native on purpose: these already switch to a controller alert themselves or ask for text.
NATIVE = {
    "PerGameSettingsPanel.swift", "CheatsPatchesManagerView.swift", "GameListView.swift",
    "BIOSListView.swift", "StorageSettingsView.swift", "VirtualPadSkinsPage.swift",
    "PadEditorView.swift", "ThemeNamePrompt.swift",
}


class ControllerPromptDialogs(unittest.TestCase):
    """Reset Appearance and Reset Audio asked through a native confirmation dialog, a
    UIAlertController that the controller cannot reach, so the pad moved the page behind it."""

    def test_only_the_listed_files_keep_native_dialogs(self):
        native = {
            path.name for path in SWIFT.rglob("*.swift")
            if re.search(r"\.(confirmationDialog|alert)\(", without_comments(read(path)))
        }
        self.assertEqual(native - NATIVE, set())

    def test_the_reset_button_asks_through_the_prompt(self):
        button = block(without_comments(read(swift("ConfirmedSettingsResetButton.swift"))),
                       "struct ConfirmedSettingsResetButton")
        self.assertIn("ControllerPrompt.shared.ask(", button)
        self.assertNotIn(".confirmationDialog(", button)

    def test_root_view_shows_and_answers_the_prompt(self):
        root = without_comments(read(swift("RootView.swift")))
        self.assertIn("if let request = ControllerPrompt.shared.request {", root)
        self.assertIn("return .prompt(request.id)", root)
        self.assertIn("ControllerPrompt.shared.answer(index)", root)
        self.assertIn("ControllerPrompt.shared.answer(nil)", root)

    def test_every_list_of_answers_has_one_for_circle(self):
        """Circle, or a tap outside, runs the cancel action. Without one the question counts as still open."""
        calls = []
        for path in SWIFT.rglob("*.swift"):
            text = without_comments(read(path))
            for call in re.finditer(r"\.controllerPrompt\(|ControllerPrompt\.shared\.ask\(", text):
                end, depth = call.end(), 1
                while depth:
                    depth += {"(": 1, ")": -1}.get(text[end], 0)
                    end += 1
                calls.append((path.name, text[call.start():end]))
        lists = [(name, call) for name, call in calls if "actions: [" in call]
        self.assertGreater(len(lists), 20)
        self.assertEqual([], [name for name, call in lists if not re.search(r"isCancel: true|\.cancel\b|\.ok\b", call)])


if __name__ == "__main__":
    unittest.main()
