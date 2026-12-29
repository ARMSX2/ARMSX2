# test_ios_ps2_mode_core.py — PS2 Mode's readers, play history and songs, run on made-up data
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT

CHECKS = r"""
import Foundation

func le(_ value: Int, _ bytes: Int) -> [UInt8] { (0..<bytes).map { UInt8(truncatingIfNeeded: value >> ($0 * 8)) } }

/// A one-triangle icon whose texture is run-length coded.
func icon(_ codes: [Int]) -> [UInt8] {
    var b = le(0x10000, 4) + le(1, 4) + le(0xF, 4) + le(0x3F800000, 4) + le(3, 4)
    for v in 0..<3 {
        b += le(v * 4096, 2) + le(-4096, 2) + le(0, 4)
        b += le(0, 2) + le(-4096, 2) + le(0, 4)
        b += le(0, 4) + [0x80, 0x80, 0x80, 0x80]
    }
    b += le(1, 4) + le(1, 4) + le(0x3F800000, 4) + le(0, 8)
    return b + le(codes.count * 2, 4) + codes.flatMap { le($0, 2) }
}

extension PS2History { @MainActor static func saved() -> PS2History { PS2History(data: nil) } }

@main struct Checks {
    static func main() {
        let red = 0x001F, blue = 0x7C00
        func texel(_ icon: PS2Icon?, _ i: Int) -> [UInt8] { Array(icon!.texture!.rgba[(i * 4)..<(i * 4 + 3)]) }
        // Runs, then two literal pixels.
        let runs = PS2Icon(icon([16382, red, 0xFFFE, blue, red]))
        precondition(texel(runs, 0) == [255, 0, 0] && texel(runs, 16382) == [0, 0, 255] && texel(runs, 16383) == [255, 0, 0])
        // A zero code is padding.
        let padded = PS2Icon(icon([8192, red, 0, 8192, blue]))
        precondition(texel(padded, 8191) == [255, 0, 0] && texel(padded, 8192) == [0, 0, 255])
        precondition(padded!.shapes[0][1] == [1, -1, 0])
        // Cut short anywhere, it is refused or read in part, never a crash.
        let whole = icon([8192, red, 0, 8192, blue])
        for length in 0..<whole.count { _ = PS2Icon(Array(whole[..<length])) }

        var sys = Array("PS2D".utf8) + le(0, 2) + le(8, 2) + [UInt8](repeating: 0, count: 956)
        sys.replaceSubrange(0xC0..<0xC0 + 12, with: Array("ＰＳ２　Ｇo".data(using: .shiftJIS)! + [0x21]))
        precondition(PS2IconSys(sys)!.titleLines == ["PS2", "Go!"], "\(PS2IconSys(sys)!.titleLines)")
        precondition(PS2IconSys(Array(sys.dropLast())) == nil)

        // The console's own play history: a first start, towers on the 14th and 24th, then no more than 127.
        var history = PS2History(data: Data())
        history.add(serial: "SLUS-20909")
        precondition(PS2History.bootName("slus_209.09") == PS2History.bootName("SLUS-20909"))
        let place = history.entries.firstIndex { $0 != nil }!
        precondition(history.entries[place]!.count == 1 && history.entries[place]!.towers == 1)
        for _ in 2...14 { history.add(serial: "SLUS-20909") }
        precondition(history.entries[place]!.count == 14 && history.entries[place]!.towers.nonzeroBitCount == 2)
        for _ in 0..<200 { history.add(serial: "SLUS-20909") }
        precondition(history.entries[place]!.towers == 0x3F && history.entries[place]!.count <= 127)
        // A damaged card's history may hold more than the console ever counts.
        for towers in [0x01, 0x3F] as [UInt8] {
            var bytes = PS2History.bootName("SLUS-20909")! + [255, towers, 0, 0, 0, 0]
            bytes += [UInt8](repeating: 0, count: 21 * 22 - bytes.count)
            var damaged = PS2History(data: Data(bytes))
            damaged.add(serial: "SLUS-20909")
            precondition(damaged.entries[0]!.count == (towers == 0x3F ? 63 : 127))
        }
        for game in 0..<30 { history.add(serial: "SLES-5\(1000 + game)") }
        precondition(history.entries.allSatisfy { $0 != nil } && history.entries[place]!.towers == 0x3F)
        history.add(serial: "homebrew")

        // The first history: the fullest one on a card, too short or empty ones passed over; else an hour of play a start.
        var small = PS2History(data: nil)
        small.add(serial: "SLUS-20909")
        precondition(PS2History(card: [small.data, history.data + [1, 2], Array(history.data.dropLast())])?.data == history.data)
        precondition(PS2History(card: [[], PS2History(data: nil).data]) == nil && PS2History(card: []) == nil)
        let timed = PS2History(playTimes: "SLUS-21050   21   1797721020  \nSLES-50000 50000 1797000000\nSCUS-1 9 9\nSLUS-20000 0 5\nx\n")
        precondition(timed.entries.compactMap { $0?.count }.sorted() == [1, 14])
        precondition(PS2History(playTimes: "SLUS-21050 9999999999 1797721020").entries.compactMap(\.self).map(\.count) == [63])

        // Two letters, then three copied from two back; cut short or reaching too far back, it is refused.
        let packed = le(5, 4) + [0x20, 0, 0, 0] + Array("ab".utf8) + [0, 1]
        precondition(PS2Bios.unpack(packed, 0..<packed.count) == Array("ababa".utf8))
        for length in 0..<packed.count { precondition(PS2Bios.unpack(packed, 0..<length) == nil) }
        precondition(PS2Bios.unpack(packed.dropLast() + [2], 0..<packed.count) == nil)

        // A two-second note with the loop marks at one and two seconds: the song goes back to the first.
        var sq = le(0, 2) + le(100, 2) + le(60, 2)
        sq += [UInt8](repeating: 0, count: 0x110 - sq.count)
        sq += [0x90, 60, 100, 100, 0xB0, 99, 20, 100, 0x80, 60, 0, 0, 0xB0, 99, 30, 0, 0xFF, 0x2F]
        let song = PS2Song(sq)
        precondition(song.notes.map { [$0.start, $0.length] } == [[0, 96_000]] && song.loop == 48_000..<96_000)
        var synth = PS2Synth(song: song, programs: [:], bd: [])
        synth.render(PS2Mix(frames: 95_999))
        precondition(synth.loopCount == 0)
        synth.render(PS2Mix(frames: 48_001))
        precondition(synth.loopCount == 2 && synth.playing)
        for length in 0..<sq.count { _ = PS2Song(Array(sq[..<length])) }

        // A junk file is no BIOS.
        let junk = FileManager.default.temporaryDirectory.appendingPathComponent("ps2-junk-\(UUID()).bin")
        try! Data((0..<4_194_304).map { _ in UInt8.random(in: 0...255) }).write(to: junk)
        precondition(PS2Bios(url: junk) == nil)
        try! FileManager.default.removeItem(at: junk)
        print("OK")
    }
}
"""


class TestPS2ModeCore(unittest.TestCase):
    def test_core(self):
        sources = [SWIFT / "PS2Mode" / name for name in ("PS2Bios.swift", "PS2Icon.swift", "PS2History.swift", "PS2Sound.swift")]
        with tempfile.TemporaryDirectory() as folder:
            checks = Path(folder) / "Checks.swift"
            checks.write_text(CHECKS, encoding="utf-8")
            binary = Path(folder) / "checks"
            built = subprocess.run(["xcrun", "swiftc", "-D", "ARMSX2_PS2_MODE", "-swift-version", "6", "-parse-as-library", "-o", str(binary),
                                    *map(str, sources), str(checks)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])


if __name__ == "__main__":
    unittest.main()
