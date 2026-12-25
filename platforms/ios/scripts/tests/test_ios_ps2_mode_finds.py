# test_ios_ps2_mode_finds.py — what PS2 Mode picks out of the cheat collections, RetroAchievements' answers and a cover source
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, read

PS2 = SWIFT / "PS2Mode"

CHECKS = r"""
import SwiftUI

enum ARMSX2RAStateKey: String { case id, gameId, title, description, badgePath, measuredProgress, points, state, category, bucket, measuredPercent, subsetId, achievementType, unlockTime, rarity, rarityHardcore }
enum CoverStore { static let defaultCoverURLTemplate = "https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/${serial}.jpg" }

struct PatchEntry { let name: String, isCheat: Bool }
%(category)s
%(offer)s
%(entry)s
enum Sets {
%(sets)s
}
enum Covers {
%(covers)s
}
enum Files {
%(files)s
}
enum PatchStore {
%(store)s
}
enum Bios {
%(bios)s
}

@main
struct Checks {
    static func main() throws {
        // By the CRC wherever it stands in the name, and by the serial only without one of those.
        let paths = ["cheats/SLUS-20946_2C6BE434.pnach", "2c6be434 - Grand Theft #1 SLUS-20946.pnach", "cheats/SLUS-20946_00000001.pnach", "x/Game SLUS-20946.pnach", "SLES-20946_9.pnach"]
        precondition(PS2PatchFinder.matches(paths, serial: "SLUS-20946", crc: "2c6be434") == Array(paths[0...1]))
        precondition(PS2PatchFinder.matches(paths, serial: "slus-20946", crc: "FFFFFFFF") == [paths[0], paths[1], paths[2], paths[3]])
        precondition(PS2PatchFinder.matches(paths, serial: "", crc: "FFFFFFFF").isEmpty)
        precondition(PS2PatchFinder.address(of: paths[1], in: "a/b")!.absoluteString == "https://raw.githubusercontent.com/a/b/main/2c6be434%%20-%%20Grand%%20Theft%%20%%231%%20SLUS-20946.pnach")

        // One by one with their lines; what stands before the first name is one of its own.
        let file = "gametitle=Test\r\npatch=1,EE,00100000,word,00000001\r\n\r\n[60 FPS]\r\nauthor=me\r\ndescription=Fast\r\npatch=1,EE,00200000,word,00000002\r\npatch=1,EE,00200004,word,00000003\r\n[Money]\r\npatch=1,EE,00300000,word,00000004\r\n"
        let found = PS2PatchFinder.entries(of: file, source: "here", isCheat: true, label: "2C6BE434")
        precondition(found.map(\.name) == ["2C6BE434", "60 FPS", "Money"] && found.allSatisfy { $0.isCheat && $0.source == "here" }, "\(found)")
        precondition(found[1].body.hasPrefix("[60 FPS]") && found[1].body.contains("00200004") && !found[1].body.contains("00300000") && !found[2].body.contains("00200000"))
        precondition(PS2PatchFinder.entries(of: "<html>404</html>", source: "", isCheat: true, label: "x").isEmpty)
        let again = PS2PatchFinder.entries(of: "[60  fps]\npatch=1,EE,00200000,word,00000009", source: "there", isCheat: true, label: "x")
        precondition(PS2PatchFinder.unique(found + again).count == 3)
        // Each is a file of its own once installed.
        guard case .valid(let one) = PnachParser.parse(found[1].body) else { preconditionFailure() }
        precondition(one.map(\.name) == ["60 FPS"])

        // In the set's order; earned in Hardcore counts first; numbers written as text; an empty set.
        let answer = #"{"ID":1,"Achievements":{"9":{"ID":9,"Title":"Last","Points":"25","DisplayOrder":"3","BadgeName":"111","Type":"win_condition"},"7":{"ID":7,"Title":"First","Description":"Do","Points":5,"DisplayOrder":1,"BadgeName":"222","DateEarned":"2016-03-12 17:47:29","DateEarnedHardcore":"2016-03-12 17:47:30","type":null},"8":{"ID":8,"Title":"Soft","Points":5,"DisplayOrder":1,"BadgeName":"","DateEarned":"2016-03-12 17:47:29","Type":"missable"}}}"#
        let entries = Sets.entries(in: Data(answer.utf8))!
        precondition(entries.map(\.id) == [7, 8, 9] && entries.map(\.isUnlocked) == [true, true, false] && entries[2].points == 25)
        precondition(entries[0].unlockDate!.timeIntervalSince1970 == 1457804850 && entries[2].unlockDate == nil && entries[1].isMissable)
        precondition(entries[0].badgePath!.hasSuffix("/Badge/222.png") && entries[2].badgePath!.hasSuffix("/111_lock.png") && entries[1].badgePath == nil)
        precondition(Sets.entries(in: Data(#"{"Achievements":[]}"#.utf8))! == [] && Sets.entries(in: Data(#"{"message":"Unauthenticated."}"#.utf8)) == nil && Sets.entries(in: Data("no".utf8)) == nil)
        let bonus = Sets.bonusSets(in: Data(#"{"sets":[{"id":1,"gameId":10,"type":0,"title":"Own"},{"id":2,"gameId":20,"type":1,"title":"Bonus"}]}"#.utf8))
        precondition(bonus.count == 1 && bonus[0].id == 2 && bonus[0].game == 20 && bonus[0].title == "Bonus" && Sets.bonusSets(in: Data()).isEmpty)

        let own = "https://raw.githubusercontent.com/me/my-covers/dev/covers/default/${serial}.jpg"
        precondition(Covers.template(" me/my-covers@dev ") == own && Covers.template("") == CoverStore.defaultCoverURLTemplate)
        precondition(Covers.template("https://a.b/{serial}.png") == "https://a.b/${serial}.png" && Covers.template("https://a.b/${serial}.png") == "https://a.b/${serial}.png")
        precondition(Covers.template("https://a.b/c.png") == nil && Covers.template("covers") == nil)
        precondition(Covers.template3D(own) == "https://raw.githubusercontent.com/me/my-covers/dev/covers/3d/${serial}.png" && Covers.template3D("https://a.b/${serial}.png").contains("xlenore/ps2-covers/main/covers/3d/"))

        precondition(Files.game(ofFile: "slus-20946_2c6be434") == "SLUS-20946_2C6BE434" && Files.game(ofFile: "2C6BE434 - Title") == "2C6BE434")
        precondition(Files.game(ofFile: "My cheats") == nil && Files.game(ofFile: "2C6BE434A") == nil && Files.game(ofFile: "") == nil)

        // A folder of files: each game's in one text, the picture ones as patches, nameless lines under
        // their file's name, and what no game can be found for left out.
        let line = "patch=1,EE,00100000,word,00000001\n"
        func item(_ name: String, _ text: String) -> (url: URL, text: String) { (URL(fileURLWithPath: "/x/\(name)"), text) }
        let folder = Files.sort([
            item("Health.pnach", "[Infinite Health]\n" + line), item("Ammo.pnach", line), item("2C6BE434.pnach", "[Widescreen 16:9]\n" + line),
            item("11111111 - Other.pnach", "[Money]\n" + line), item("SLES-50000_22222222.pnach", "[Lives]\n" + line),
            item("33333333.pnach", "[Lost]\n" + line), item("Broken.pnach", "hello"), item("readme.txt", "hello"),
        ], crc: "2C6BE434", names: ["11111111": "SLUS-20001_11111111"])
        precondition(folder.skipped == ["33333333.pnach", "Broken.pnach"], "\(folder.skipped)")
        let mine = Files.Place(file: nil, isCheat: true)
        precondition(folder.parts[mine]!.names == ["Health.pnach", "Ammo.pnach"] && folder.parts.count == 4)
        guard case .valid(let cheats) = PnachParser.parse(folder.parts[mine]!.text) else { preconditionFailure() }
        precondition(cheats.map(\.name) == ["Infinite Health", "Ammo"], "\(cheats.map(\.name))")
        precondition(folder.parts[Files.Place(file: nil, isCheat: false)]!.names == ["2C6BE434.pnach"])
        precondition(folder.parts[Files.Place(file: "SLUS-20001_11111111", isCheat: true)] != nil && folder.parts[Files.Place(file: "SLES-50000_22222222", isCheat: true)] != nil)

        // Old files are often Latin-1; a BIOS of the same name is left alone, the same file is not missed.
        let disk = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString), here = disk.appendingPathComponent("here")
        defer { try? FileManager.default.removeItem(at: disk) }
        for name in ["here", "a", "b"] { try FileManager.default.createDirectory(at: disk.appendingPathComponent(name), withIntermediateDirectories: true) }
        let a = disk.appendingPathComponent("a/bios.bin"), b = disk.appendingPathComponent("b/bios.bin")
        try Data([0x63, 0x61, 0x66, 0xE9]).write(to: a)
        try Data([1]).write(to: b)
        precondition(PatchStore.text(of: a) == "caf\u{E9}" && PatchStore.text(of: disk.appendingPathComponent("no")) == nil)
        precondition(Bios.copy(a, into: here) && Bios.copy(a, into: here) && !Bios.copy(b, into: here))
        precondition(FileManager.default.contentsEqual(atPath: a.path, andPath: here.appendingPathComponent("bios.bin").path))
        print("ok")
    }
}
"""


def functions(name, needles):
    text = read(PS2 / name)
    return "\n".join(block(text, needle) for needle in needles)


class PS2ModeFindsTests(unittest.TestCase):
    def test_finds(self):
        checks_text = CHECKS % {
            "category": block(read(SWIFT / "Cheats/PatchModels.swift"), "enum PatchCategory"),
            "offer": block(read(SWIFT / "Cheats/PatchModels.swift"), "struct PatchOffer"),
            "entry": block(read(SWIFT / "Gameplay/RetroAchievementsGamePanel.swift"), "struct RetroAchievementEntry"),
            "sets": functions("PS2AchievementSets.swift", ["nonisolated static func number(", "nonisolated static func entries(", "nonisolated static func bonusSets("]),
            "covers": functions("PS2Covers.swift", ["static func template(", "static func template3D("]),
            "files": functions("PS2Patches.swift", ["nonisolated static func game(ofFile", "struct Place", "struct FolderFiles", "nonisolated static func sort("]),
            "store": "\n".join(block(read(SWIFT / "Cheats/PatchStore.swift"), needle) for needle in ["nonisolated static func importLabel(", "nonisolated static func text(of"]),
            "bios": functions("PS2BiosManager.swift", ["nonisolated static func copy("]),
        }
        with tempfile.TemporaryDirectory() as folder:
            checks, program = Path(folder, "Checks.swift"), Path(folder, "checks")
            checks.write_text(checks_text)
            sources = [PS2 / "PS2PatchFinder.swift", SWIFT / "Cheats/PnachParser.swift", checks]
            subprocess.run(["swiftc", "-D", "ARMSX2_PS2_MODE", "-swift-version", "6", "-parse-as-library", *map(str, sources), "-o", str(program)], check=True)
            done = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout), (0, "ok\n"), done.stderr)


if __name__ == "__main__":
    unittest.main()
