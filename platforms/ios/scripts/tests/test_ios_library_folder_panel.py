"""The folder panel is worked by a controller."""

import re
import unittest

from ios_source import block, read, swift


class FolderPanel(unittest.TestCase):
    """The library caught every press while the panel was open, so only Circle did anything."""

    def test_the_library_lets_go_of_the_controller(self):
        captured = block(read(swift("GameLibraryControllerCoordinator.swift")),
                         "var manuallyCapturedControllerPresentationActive: Bool")
        self.assertIn("&& library.arrangement.styledFolder == nil", captured)

    def test_every_row_it_moves_to_exists(self):
        panel = block(read(swift("LibraryFolderViews.swift")), "struct LibraryFolderStylePanel: View")
        order = set(re.findall(r'"(folder\.[a-z]+)"', panel.split("declaredTargetOrder:")[1].split(".fullScreenCover")[0]))
        rows = set(re.findall(r'id: "(folder\.[a-z]+)"', panel))
        self.assertGreater(len(rows), 5)
        self.assertEqual(order, rows)


if __name__ == "__main__":
    unittest.main()
