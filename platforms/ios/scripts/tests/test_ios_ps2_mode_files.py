# test_ios_ps2_mode_files.py — which files PS2 Mode takes for a save state or a memory card
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, bridge_text, read, without_comments

CHECKS = r"""
import Foundation

enum SaveStateSlot { static let autoSlot = -1 }
struct SaveStateFile { let slot: Int; let fileName: String; let modified: Date }
struct State {
    let url: URL, serial: String, stem: String, file: SaveStateFile
    %(state)s
    %(backup)s
}
%(shared)s
enum Files {
    nonisolated static let superblock = "_pcsx2_superblock"
    %(card)s
}

func file(_ name: String, _ size: Int, _ start: [UInt8] = []) -> URL {
    let url = FileManager.default.temporaryDirectory.appendingPathComponent("\(ProcessInfo.processInfo.processIdentifier)-\(name)")
    try! (Data(start) + Data(count: size - start.count)).write(to: url)
    return url
}

let named = { (name: String) in State(URL(fileURLWithPath: "/sstates/" + name)) }
let first = named("SLUS-21050 (BEBF8793).01.p2s")!
precondition(first.serial == "SLUS-21050" && first.stem == "SLUS-21050 (BEBF8793)" && first.file.slot == 1 && !first.isBackup)
precondition(named("SLUS-21050 (BEBF8793).autosave.p2s")?.file.slot == SaveStateSlot.autoSlot)
precondition(named("SLUS-21050 (BEBF8793).10.p2s")?.file.slot == 10)
for name in ["SLUS-21050 (BEBF8793).01.p2s.backup", "SLUS-21050.01.p2s", "SLUS-21050 (BEBF8793).99.p2s", " (BEBF8793).01.p2", "x.p2s"] {
    precondition(named(name) == nil, name)
}
precondition(named("backups/1700000000000/SLUS-21050 (BEBF8793).01.p2s")!.isBackup)

precondition(Files.isCard(file("8.ps2", 8_650_752)) && Files.isCard(file("64.ps2", 69_206_016)) && Files.isCard(file("1.mcr", 131_072)))
precondition(!Files.isCard(file("game.bin", 8_388_608)) && !Files.isCard(file("empty.ps2", 0)))
let folder = FileManager.default.temporaryDirectory.appendingPathComponent("\(UUID()).ps2", isDirectory: true)
try! FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
precondition(!Files.isCard(folder))
try! Data(count: 512).write(to: folder.appendingPathComponent("_pcsx2_superblock"))
precondition(Files.isCard(folder))
let zip = file("a.p2s", 64, [0x50, 0x4B, 3, 4])
precondition(SaveStateImport.isState(zip) && !SaveStateImport.isState(file("b.p2s", 64)) && !SaveStateImport.isState(file("c.p2s", 2)))

let game = "SLUS-21050 (BEBF8793)"
for name in [".01.p2s", ".10.p2s", ".autosave.p2s", ".autosave.2.p2s", ".resume.p2s", ".01 2.p2s", ".01 (1).P2S", ".01-1.p2s"] {
    precondition(SaveStateImport.stem(of: game + name) == game, name)
}
for name in ["my save.p2s", "SLUS-21050.01.p2s", game + ".01.p2s.backup", game + ".p2s", game + ".001.p2s"] {
    precondition(SaveStateImport.stem(of: name) == nil, name)
}
let states = FileManager.default.temporaryDirectory.appendingPathComponent("\(UUID())", isDirectory: true)
let taken = states.appendingPathComponent(game + ".02.p2s")
precondition(SaveStateImport.copy(file("d.p2s", 64), stem: game, to: states) == .failed)
precondition(SaveStateImport.copy(zip, stem: game, to: states) == .slot(1))
try! Data([1]).write(to: taken)
for slot in 3...8 { precondition(SaveStateImport.copy(zip, stem: game, to: states) == .slot(slot)) }
precondition(SaveStateImport.copy(zip, stem: game, to: states) == .full && (try! Data(contentsOf: taken)) == Data([1]))
print("OK")
"""


def body(text, opening):
    return opening + block(text, opening).split(opening, 1)[-1]


class PS2ModeFiles(unittest.TestCase):
    def test_names_and_cards(self):
        states, cards = read(SWIFT / "PS2Mode/PS2SavedStates.swift"), read(SWIFT / "PS2Mode/PS2Cards.swift")
        with tempfile.TemporaryDirectory() as folder:
            checks = Path(folder) / "main.swift"
            checks.write_text(CHECKS % {
                "state": body(states, "nonisolated init?(_ url: URL) {"),
                "backup": body(states, "var isBackup: Bool {"),
                "shared": read(SWIFT / "Gameplay/SaveStateImport.swift").replace("import Foundation", ""),
                "card": body(cards, "nonisolated static func isCard(_ url: URL) -> Bool {"),
            }, encoding="utf-8")
            ran = subprocess.run(["xcrun", "swiftc", "-O", "-assert-config", "Debug", "-enable-bare-slash-regex", "-o", folder + "/checks", str(checks)],
                                 capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stderr)
            ran = subprocess.run([folder + "/checks"], capture_output=True, text=True, env={"TMPDIR": folder})
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])

    def test_a_picked_state_must_be_of_the_game_that_boots(self):
        boot = block(without_comments(bridge_text()), "void ARMSX2IOSCompleteGameBoot(")
        self.assertLess(boot.index('starts_with(fmt::format("{} ({:08X}).", serial, crc))'), boot.index("VMManager::LoadState("))
        self.assertLess(boot.index("ARMSX2BackupAssignedMemoryCards("), boot.index("VMManager::LoadState("))


if __name__ == "__main__":
    unittest.main()
