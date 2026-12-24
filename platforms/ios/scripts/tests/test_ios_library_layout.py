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

// A CHD takes the place of its ISO, loose or in a folder, and is not listed twice.
layout.move("e", beside: "b", after: true, in: nil, games: games + ["e"])
layout.rename("a", to: "e")
expect(layout.keys(in: nil, games: ["b", "c", "d", "e"]), ["d", "e", "b", "c"], "renamed")
let filed = LibraryLayout.Folder(name: "H", coverGame: "b", members: ["b", "c"])
layout.insert(filed)
layout.rename("b", to: "e")
expect(layout.keys(in: filed.id, games: ["c", "d", "e"]), ["e", "c"], "renamed in the folder")
expect(layout.keys(in: nil, games: ["c", "d", "e"]), ["d", filed.id], "renamed out of the list")
expect([layout.folders[0].coverGame ?? ""], ["e"], "folder cover")

let copy = try! JSONDecoder().decode(LibraryLayout.self, from: JSONEncoder().encode(layout))
if copy != layout { print("saved and read back differ") }
"""


ENTRY_DRIVER = """
import Foundation

struct ARMSX2GameLibraryKey: Hashable, Sendable {
    let name: String
    static let title = Self(name: "title"), serial = Self(name: "serial"), region = Self(name: "region")
}
struct CoverGameInfo { let name: String, fileURL: URL?, metadata: [ARMSX2GameLibraryKey: String], hasCover: Bool }

let apps = "/var/mobile/Containers/Data/Application/", old = "0A1B2C3D-0000-4000-8000-00000000000A"
for (path, key) in [
    (apps + old + "/Documents/iso/Ico.iso", "local:Ico.iso"),
    (apps + old + "/Documents/iso/Action/Ico.elf", "local:Action/Ico.elf"),
    (apps + old + "/Documents/Ico.iso", "local:Ico.iso"),
    (apps + old + "/Documents/hostfs/Ico.elf", "local:hostfs/Ico.elf"),
    ("/var/mobile/Library/USB/iso/Ico.iso", "external:/var/mobile/Library/USB/iso/Ico.iso"),
] {
    let made = ISOEntry.libraryKey(forPath: path, documents: apps + "FFFFFFFF-0000-4000-8000-00000000000B/Documents")
    if made != key { print("old key", path, made) }
}

let game = ISOEntry(name: "Action/SCES_501.33.iso", fileURL: nil, bootPath: nil, coverURL: nil, coverSignature: nil,
                    metadata: [.title: "Pokémon War II", .serial: "SCES-50133"], size: 0, isFavorite: false)
for text in ["pokemon", "war poke", "war\u3000poke", "sces-501", "action"] where !game.matches(text) { print("missed", text) }
for text in ["war III", "racing war"] where game.matches(text) { print("wrong", text) }
"""


class LibraryLayoutTests(unittest.TestCase):
    def run_driver(self, source, driver):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "main.swift").write_text(driver, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(swift(source)), str(build / "main.swift"),
                            "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")

    def test_folders_and_order(self):
        self.run_driver("LibraryLayout.swift", DRIVER)

    def test_saved_key_and_search(self):
        self.run_driver("ISOEntry.swift", ENTRY_DRIVER)


if __name__ == "__main__":
    unittest.main()
