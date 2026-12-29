# test_ios_ps2_mode_disc_icons.py — PS2 Mode lists the files of a disc and of the volumes inside its CVM files
# SPDX-License-Identifier: GPL-3.0+

import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, read

SECTOR = 2048

CHECK = r"""
import Foundation

enum PS2Bios {
    static func u32(_ d: [UInt8], _ o: Int) -> Int { (0..<4).reduce(0) { $0 | Int(d[o + $1]) << ($1 * 8) } }
}

struct Disc {
    static let sector = 2_048
    let bytes = [UInt8](try! Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1])))
    func read(_ o: Int, _ n: Int) -> [UInt8] { o < bytes.count ? Array(bytes[o..<min(o + n, bytes.count)]) : [] }
    %s
}
for file in Disc().files() { print(file.path, file.lba, file.size, file.isVolume, file.base, file.ext) }
"""


def record(name, lba, size, is_folder=False):
    raw = name if isinstance(name, bytes) else name.encode() + b";1"
    length = 33 + len(raw) + (len(raw) + 1) % 2
    head = struct.pack("<BBI4xI4x7xB6xB", length, 0, lba, size, 2 if is_folder else 0, len(raw))
    return (head + raw).ljust(length, b"\0")


def volume(files):
    """An ISO volume: its descriptor at sector 16, its folder at 17, its files from 18 on."""
    listing, data = record(b"\0", 17, SECTOR, True) + record(b"\1", 17, SECTOR, True), b""
    for name, content in files:
        listing += record(name, 18 + len(data) // SECTOR, len(content))
        data += content.ljust(-(-len(content) // SECTOR) * SECTOR, b"\0")
    descriptor = bytearray(SECTOR)
    descriptor[:6] = b"\1CD001"
    descriptor[158:162], descriptor[166:170] = struct.pack("<I", 17), struct.pack("<I", SECTOR)
    return bytes(16 * SECTOR) + bytes(descriptor) + listing.ljust(SECTOR, b"\0") + data


class DiscIconTests(unittest.TestCase):
    def test_a_cvm_volume_is_listed_with_the_disc(self) -> None:
        cvm = b"CVMH".ljust(0x1800, b"\0") + volume([("SAVE.DATA.ICO", b"i" * 100)])
        disc = volume([("SYSTEM.CNF", b"x"), ("ROFS.CVM", cvm), ("FAKE.CVM", bytes(len(cvm)))])
        source = read(SWIFT / "PS2Mode/PS2DiscIcons.swift")
        parts = [block(source, start) for start in (
            "private struct File {", "private func read(_ file: File", "private func files()",
            "private func volume(", "private func walk(")]
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / "disc.iso").write_bytes(disc)
            (folder / "main.swift").write_text(CHECK % "\n".join(parts).replace("private ", ""))
            subprocess.run(["xcrun", "swiftc", folder / "main.swift", "-o", folder / "check"], check=True)
            out = subprocess.run([folder / "check", folder / "disc.iso"], check=True, capture_output=True, text=True).stdout
        inner = 19 + 0x1800 // SECTOR + 18
        self.assertEqual(out.splitlines(), [
            "\\SYSTEM.CNF 18 1 false SYSTEM CNF",
            f"\\ROFS.CVM 19 {len(cvm)} true ROFS CVM",
            f"\\FAKE.CVM {19 + len(cvm) // SECTOR} {len(cvm)} false FAKE CVM",
            f"\\ROFS.CVM\\SAVE.DATA.ICO {inner} 100 false SAVE.DATA ICO",
        ])


if __name__ == "__main__":
    unittest.main()
