import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import ROOT, block, bridge_text, read, swift, without_comments


DRIVER = """
import Foundation

enum ARMSX2Bridge {
    static func memoryCardDirectory() -> String { CommandLine.arguments[1] }
    static func saveFile(inArchive url: URL) -> Data? { nil }
}

for path in CommandLine.arguments.dropFirst(2) {
    do { print(try PS2SaveFile.makeCard(from: URL(filePath: path), named: "A/B")) } catch { print("refused") }
}
"""

FOLDER = b"BASLUS-20062GTA30000"
FILES = {b"icon.sys": b"PS2D" + bytes(960), b"save": bytes(range(256)) * 5}


def psu(files=FILES):
    def record(name, mode, size):
        return struct.pack("<HHI", mode, 0, size).ljust(64, b"\0") + name.ljust(448, b"\0")

    data = record(FOLDER, 0x8427, len(files) + 2) + record(b".", 0x8427, 0) + record(b"..", 0x8427, 0)
    for name, body in files.items():
        data += record(name, 0x8497, len(body)) + body + bytes(-len(body) % 1024)
    return data


def psv():
    head = bytearray(0xA0)
    head[0:4] = b"\0VSP"
    struct.pack_into("<I", head, 0x3C, 2)
    struct.pack_into("<I", head, 0x64, len(FILES))
    head[0x80:0x80 + len(FOLDER)] = FOLDER
    start = len(head) + 60 * len(FILES)
    entries = bodies = b""
    for name, body in FILES.items():
        entries += bytes(16) + struct.pack("<II", len(body), 0x8497) + name.ljust(32, b"\0")
        entries += struct.pack("<I", start + len(bodies))
        bodies += body
    return bytes(head) + entries + bodies


class PS2SaveTests(unittest.TestCase):
    def test_saves_become_cards(self):
        card = b"Sony PS2 Memory Card Format 1.2.0.0"
        inputs = {
            "a.psu": psu(), "b.psv": psv(), "c.ps2": card.ljust(8 * 2048 * 528, b"\0"),
            "d.bin": card.ljust(8 * 2048 * 512, b"\0"), "cut.psu": psu()[:3000],
            "path.psu": psu({b"../x": b"1" * 2000}), "text.psu": b"hello" * 1000,
        }
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            cards = build / "cards"
            cards.mkdir()
            for name, data in inputs.items():
                (build / name).write_bytes(data)
            (build / "main.swift").write_text(DRIVER)
            subprocess.run(["xcrun", "swiftc", "-swift-version", "6", "main.swift", swift("PS2SaveFile.swift"), "-o", "run"],
                           cwd=build, check=True)
            output = subprocess.run([build / "run", cards, *(build / name for name in inputs)],
                                    capture_output=True, text=True, check=True).stdout.split("\n")[:-1]
            self.assertEqual(output, ["A_B.ps2", "A_B 2.ps2", "A_B 3.ps2", "A_B.mc2", "refused", "refused", "refused"])
            for name in output[:2]:
                self.assertEqual((cards / name / "_pcsx2_superblock").stat().st_size, 8192)
                saved = {file.name.encode(): file.read_bytes() for file in (cards / name / FOLDER.decode()).iterdir()}
                self.assertEqual(saved, FILES)

    def test_a_running_game_keeps_its_cards(self):
        bridge = without_comments(bridge_text())
        self.assertNotIn("EmuConfig", block(bridge, "+ (void)setMemoryCardName:"))
        changes = block(read(ROOT / "pcsx2/VMManager.cpp"), "void VMManager::CheckForConfigChanges(const Pcsx2Config& old_config)\n{")
        self.assertLess(changes.index("std::begin(EmuConfig.Mcd)"), changes.index("CheckForMemoryCardConfigChanges(old_config)"))


if __name__ == "__main__":
    unittest.main()
