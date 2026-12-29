# test_ios_ps2_mode_icon_colours.py — PS2 Mode takes a room's colour from a save's icon.sys
# SPDX-License-Identifier: GPL-3.0+

import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, read

CHECK = r"""
import Foundation
import simd

enum PS2Bios {
    static func u16(_ d: [UInt8], _ o: Int) -> Int { Int(d[o]) | Int(d[o + 1]) << 8 }
    static func u32(_ d: [UInt8], _ o: Int) -> Int { u16(d, o) | u16(d, o + 2) << 16 }
    static func f32(_ d: [UInt8], _ o: Int) -> Float { Float(bitPattern: UInt32(u32(d, o))) }
}
%s
for path in CommandLine.arguments.dropFirst() {
    let sys = PS2IconSys([UInt8](try! Data(contentsOf: URL(fileURLWithPath: path))))!
    let light = sys.light.map { "\(Int(($0.x * 100).rounded())) \(Int(($0.y * 100).rounded())) \(Int(($0.z * 100).rounded()))" }
    print(light ?? "none", Int(sys.backdrop[0].x))
}
"""


def icon_sys(alpha, colour):
    head = bytearray(964)
    head[:4] = b"PS2D"
    struct.pack_into("<I", head, 0x0C, alpha)
    for corner in range(4):
        struct.pack_into("<4I", head, 0x10 + corner * 16, *colour, 0)
    return bytes(head)


class IconColourTests(unittest.TestCase):
    def test_a_room_takes_the_icons_colour_at_full_brightness(self) -> None:
        cases = [
            # 128 is full: twice it is no brighter, and half red is lit as red.
            (icon_sys(128, (64, 0, 0)), "100 0 0 127"),
            (icon_sys(200, (255, 128, 0)), "100 100 0 255"),
            # At no opacity the console's dark blue is left; black at full has no colour to give.
            (icon_sys(0, (128, 0, 0)), "35 55 100 26"),
            (icon_sys(128, (0, 0, 0)), "none 0"),
            (icon_sys(128, (0xFFFFFFFF, 0, 0)), "100 0 0 255"),
        ]
        source = block(read(SWIFT / "PS2Mode/PS2Icon.swift"), "struct PS2IconSys {")
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / "main.swift").write_text(CHECK % source)
            subprocess.run(["xcrun", "swiftc", "-o", folder / "check", folder / "main.swift"], check=True)
            paths = []
            for index, (content, _) in enumerate(cases):
                paths.append(folder / f"{index}.sys")
                paths[-1].write_bytes(content)
            out = subprocess.run([folder / "check", *paths], check=True, capture_output=True, text=True).stdout
        self.assertEqual(out.splitlines(), [expected for _, expected in cases])


if __name__ == "__main__":
    unittest.main()
