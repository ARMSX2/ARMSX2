# test_ios_ps2_mode_midi.py — the notes PS2 Mode's CD player finds in MIDI files and ringtones, and their sound
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT

CHECKS = r"""
import Foundation

func near(_ a: Double, _ b: Double) -> Bool { abs(a - b) < 0.001 }
func bits(_ parts: [(Int, Int)]) -> Data {
    let text = parts.map { value, count in String(repeating: "0", count: count - String(value, radix: 2).count) + String(value, radix: 2) }.joined()
    let whole = text + String(repeating: "0", count: (8 - text.count % 8) % 8)
    return Data(stride(from: 0, to: whole.count, by: 8).map { UInt8(whole.dropFirst($0).prefix(8), radix: 2)! })
}
func midi(_ tracks: [[UInt8]], division: [UInt8] = [0, 96]) -> Data {
    var data = Array("MThd".utf8) + [0, 0, 0, 6, 0, 1, 0, UInt8(tracks.count)] + division
    for track in tracks { data += Array("MTrk".utf8) + [0, 0, UInt8(track.count >> 8), UInt8(track.count & 255)] + track }
    return Data(data)
}
func song(_ text: String, _ type: String) -> PS2Midi? { PS2Midi(Data(text.utf8), type: type) }

@main
struct Checks {
    static func main() throws {
        // A beat at 120, then one at 60: the tempo of one track counts for the other. The second note leaves its status out.
        let tempo: [UInt8] = [0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20, 96, 0xFF, 0x51, 3, 0x0F, 0x42, 0x40, 0, 0xFF, 0x2F, 0]
        let track: [UInt8] = [0, 0xC1, 40, 0, 0xB1, 7, 127, 0, 0x91, 60, 100, 96, 60, 0, 0, 64, 90, 0x81, 0x40, 64, 0, 0, 0xFF, 0x2F, 0]
        let two = PS2Midi(midi([tempo, track]), type: "mid")!
        precondition(two.notes.map(\.key) == [60, 64] && two.notes[0].program == 40 && two.notes[0].volume == 1)
        precondition(near(two.notes[0].length, 0.5) && near(two.notes[1].start, 0.5) && near(two.notes[1].length, 2))
        // In another file's middle, as XMF has it; cut off, it still ends.
        precondition(PS2Midi(Data("XMF_1.00....".utf8) + midi([tempo, track]), type: "xmf")!.notes == two.notes)
        precondition(PS2Midi(midi([tempo, track]).dropLast(8), type: "mid")!.notes.count == 2)
        // The pedal holds a note; film frames instead of beats: 25 a second, 40 parts each.
        let pedal: [UInt8] = [0, 0xB0, 64, 127, 0, 0x90, 60, 100, 100, 0x80, 60, 0, 0x87, 0x04, 0xB0, 64, 0]
        precondition(near(PS2Midi(midi([pedal], division: [0xE7, 40]), type: "mid")!.notes[0].length, 1))
        precondition(near(PS2Midi(midi([[0, 0xE0, 0, 0x60, 0, 0x90, 60, 100, 96, 0x80, 60, 0]]), type: "mid")!.bends[0]![0].by, 1))
        // A reset for the synth first, a mark in between, and a drum let go of at once.
        let reset: [UInt8] = [0, 0xF0, 5, 0x7E, 0x7F, 9, 1, 0xF7, 0, 0x99, 36, 100, 0, 36, 0, 96, 0xFF, 6, 1, 65, 0, 38, 100, 96, 38, 0]
        let drums = PS2Midi(midi([reset]), type: "mid")!.notes
        precondition(drums.map(\.key) == [36, 38] && drums[0].start == 0 && near(drums[0].length, 0.02) && near(drums[1].start, 0.5) && near(drums[1].length, 0.5), "\(drums)")
        for size in 0..<40 { _ = PS2Midi(midi([tempo, track]).prefix(size), type: "mid") }
        precondition(PS2Midi(Data("MThd".utf8), type: "mid") == nil && PS2Midi(Data(), type: "ota") == nil && song("nothing", "rtttl") == nil && song("", "imy") == nil)

        // A 440 Hz A, a half longer sharp one an octave up, silence, and the length and octave of the settings.
        let ring = song("Test:d=8,o=5,b=120:4a4, 4a#5., p, c", "rtttl")!.notes
        precondition(ring.map(\.key) == [69, 82, 72] && near(ring[1].start, 0.5) && near(ring[2].start, 0.5 + 0.75 + 0.25))
        precondition(song("T:o=5,d=4,b=60:c,8d#,e.5", "rtx")!.notes.map(\.key) == [72, 75, 76])
        let melody = song("BEGIN:IMELODY\r\nBEAT:60\r\nVOLUME:V8\r\nMELODY:ledon*3a2#c3(r3d2@2)vibeonV+e4;\r\nEND:IMELODY\r\n", "imy")!.notes
        precondition(melody.map(\.key) == [69, 61, 62, 62, 64] && near(melody[1].start, 1) && near(melody[2].start, 2) && near(melody[4].volume, 9.0 / 15))
        // A line that goes on in the next; louder than there is; and one far too long, which must not take minutes.
        let folded = song("BEGIN:IMELODY\r\nVOLUME:9223372036854775807\r\nMELODY:V+c3\r\n d3\r\n V9223372036854775807V+e3\r\n", "imy")!.notes
        precondition(folded.map(\.key) == [72, 74, 76] && folded[2].volume == 1, "\(folded)")
        precondition(song("T::" + String(repeating: "c,", count: 1_000_000), "rtttl")!.notes.count < 10_000)
        // Title "t", a pattern of two notes twice, then that pattern again.
        let head = [(2, 8), (0b0100101, 7), (0, 1), (0b0011101, 7), (1, 3), (1, 4), (0x74, 8), (2, 8)]
        let notes = [(0, 3), (0, 2), (1, 4), (4, 8), (4, 3), (13, 5), (2, 3), (0, 2), (1, 3), (10, 4), (2, 3), (0, 2), (1, 3), (0, 4), (2, 3), (0, 2)]
        let nokia = PS2Midi(bits(head + notes + [(0, 3), (0, 2), (0, 4), (0, 8)]), type: "ota")!.notes
        precondition(nokia.map(\.key) == [69, 69, 69] && near(nokia[1].start, 240.0 / 112 / 2), "\(nokia)")

        // Its sound: as long as the song, the pitch right, not silent and never past its limits.
        let file = URL(fileURLWithPath: CommandLine.arguments[1])
        let began = Date.now
        precondition(song("T:d=1,o=4,b=60:a", "rtttl")!.write(to: file))
        let wav = try Data(contentsOf: file), sound = wav.dropFirst(44).withUnsafeBytes { Array($0.bindMemory(to: Int16.self)) }
        precondition(wav.prefix(4) == Data("RIFF".utf8) && abs(sound.count / 2 - Int(4.68 * 44100)) < 200)
        let left = stride(from: 0, to: 44100 * 2, by: 2).map { Int(sound[$0]) }
        let turns = zip(left, left.dropFirst()).filter { $0 < 0 && $1 >= 0 }.count
        precondition((438...442).contains(turns), "\(turns)")
        precondition(left.map(abs).max()! > 2000 && sound.suffix(200).allSatisfy { abs(Int($0)) < 40 })
        // Sixty loud notes at once, drums among them.
        var all: [UInt8] = []
        for key in 30..<90 { all += [0, key % 4 == 0 ? 0x99 : 0x90, UInt8(key), 127] }
        precondition(PS2Midi(midi([all + [96, 0xB0, 123, 0]]), type: "mid")!.write(to: file))
        print("ok \(Date.now.timeIntervalSince(began))")
    }
}
"""


class PS2ModeMidiTests(unittest.TestCase):
    def test_songs(self):
        with tempfile.TemporaryDirectory() as folder:
            checks, program = Path(folder, "Checks.swift"), Path(folder, "checks")
            checks.write_text(CHECKS)
            subprocess.run(["swiftc", "-D", "ARMSX2_PS2_MODE", "-swift-version", "6", "-O", "-parse-as-library", str(SWIFT / "PS2Mode/PS2Midi.swift"), str(checks), "-o", str(program)], check=True)
            done = subprocess.run([str(program), str(Path(folder, "song.wav"))], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("ok", done.stdout)


if __name__ == "__main__":
    unittest.main()
