import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import swift


DRIVER = """
import Foundation

struct SavedPaletteColor: Codable, Equatable { let hex: String }

func expect(_ got: [String], _ want: [String], _ what: String) { if got != want { print(what, got) } }

let games = ["a", "b", "c", "d"]
var layout = LibraryLayout()
expect(layout.keys(in: nil, games: games), games, "nothing arranged")

// A folder comes first while the games still follow their normal order.
var folder = LibraryLayout.Folder(name: "F", members: ["b", "c"])
folder.id = "F"
layout.insert(folder)
expect(layout.keys(in: nil, games: games), ["F", "a", "d"], "new folder")
expect(layout.keys(in: "F", games: games), ["b", "c"], "inside the folder")

// After a move the player's order stays, and a new game goes to the end.
layout.move("d", beside: "F", after: false, in: nil, games: games)
expect(layout.keys(in: nil, games: games), ["d", "F", "a"], "moved game")
expect(layout.keys(in: nil, games: ["0"] + games), ["d", "F", "a", "0"], "new game")
layout.move("c", beside: "b", after: false, in: "F", games: games)
expect(layout.keys(in: "F", games: games), ["c", "b"], "moved inside the folder")

// A drive that is gone hides its games but keeps their place.
expect(layout.keys(in: nil, games: ["a", "b"]), ["F", "a"], "drive gone")
expect(layout.keys(in: "F", games: ["a", "b"]), ["b"], "drive gone, folder")
expect(layout.keys(in: nil, games: games), ["d", "F", "a"], "drive back")

// Two games become a folder where the second one was; a third joins it.
let made = layout.group("a", with: "d", name: "G", games: games)!
expect(layout.keys(in: nil, games: games), [made.id, "F"], "grouped")
expect(layout.keys(in: made.id, games: games), ["d", "a"], "group members")

// The last game taken out also removes the folder.
layout.release("c", from: "F")
expect(layout.keys(in: nil, games: games), [made.id, "F", "c"], "taken out")
layout.release("b", from: "F")
expect(layout.keys(in: nil, games: games), [made.id, "b", "c"], "emptied")
layout.dissolve(made.id)
expect(layout.keys(in: nil, games: games), ["d", "a", "b", "c"], "dissolved")

let copy = try! JSONDecoder().decode(LibraryLayout.self, from: JSONEncoder().encode(layout))
if copy != layout { print("saved and read back differ") }
"""


class LibraryLayoutTests(unittest.TestCase):
    def test_folders_and_order(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(swift("LibraryLayout.swift")), str(build / "main.swift"),
                            "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
