# test_ios_ps2_mode_media.py — where PS2 Mode's DVD player lays a video and picks it up, and how it reads release notes
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, read

CHECKS = r"""
import Foundation

func ps2Text(_ text: String) -> String { text }
func near(_ a: SIMD2<Float>, _ b: SIMD2<Float>) -> Bool { simd_length(a - b) < 0.01 }
let wide = SIMD2<Float>(1920, 1080), phone = SIMD2<Float>(2796, 1290)
@MainActor func place(_ video: SIMD2<Float>, _ screen: SIMD2<Float>, tv: Int = 0, mode: Int = 0, aspect: Int = 0) -> PS2DvdPicture.Place {
    PS2DvdPicture.place(video, on: screen, tvType: tv, mode: mode, aspect: aspect)
}

@main
struct Checks {
    @MainActor static func main() {
        // Whole and in the middle, with its own shape.
        let film = place([1280, 720], phone)
        precondition(near(film.to - film.from, [1290 * 16 / 9, 1290]) && near(film.from + film.to, phone) && near(film.uvFrom, .zero) && near(film.uvTo, [1, 1]))
        // Stretched; filled with top and bottom cut alike; one to one.
        precondition(near(place([640, 480], phone, mode: 1).size, phone))
        let zoomed = place([1280, 720], phone, mode: 2)
        precondition(near(zoomed.from, .zero) && near(zoomed.to, phone) && zoomed.uvFrom.x == 0 && zoomed.uvFrom.y > 0.08 && near(zoomed.uvFrom + zoomed.uvTo, [1, 1]))
        let small = place([640, 480], wide, mode: 3)
        precondition(near(small.to - small.from, [640, 480]))
        let large = place([3840, 2160], wide, mode: 3)
        precondition(near(large.to - large.from, wide) && near(large.uvFrom, [0.25, 0.25]))
        // A 4:3 set: bars above and below, or the sides cut.
        let letterbox = place([1280, 720], wide, tv: 1), panScan = place([1280, 720], wide, tv: 2)
        precondition(near(letterbox.to - letterbox.from, [1440, 810]) && near(letterbox.uvFrom, .zero))
        precondition(near(panScan.to - panScan.from, [1440, 1080]) && near(panScan.uvFrom, [0.125, 0]))
        // Another shape than its pixels say, and nothing known yet.
        precondition(near(place([720, 480], wide, aspect: 1).size, [1440, 1080]) && near(place(.zero, wide).size, wide))

        for key in ["ps2.dvd.resume", "ps2.dvd.aspect"] { UserDefaults.standard.removeObject(forKey: key) }
        PS2DvdResume.keep(75, of: 100, for: "a")
        precondition(PS2DvdResume.place(of: "a") == 75 && PS2DvdResume.place(of: "b") == 0)
        PS2DvdResume.keep(99.5, of: 100, for: "a")
        precondition(PS2DvdResume.place(of: "a") == 0)
        PS2DvdResume.keep(50, of: 0, for: "a")
        PS2DvdResume.keep(0.5, of: 100, for: "a")
        precondition(PS2DvdResume.place(of: "a") == 0)
        for index in 0...200 { PS2DvdResume.keep(5, of: 100, for: "v\(index)") }
        precondition(PS2DvdResume.place(of: "v0") == 0 && PS2DvdResume.place(of: "v1") == 5 && PS2DvdResume.place(of: "v200") == 5)
        PS2DvdPicture.setAspect(2, of: "a")
        precondition(PS2DvdPicture.aspect(of: "a") == 2 && PS2DvdPicture.aspect(of: "b") == 0)
        PS2DvdPicture.setAspect(0, of: "a")
        precondition(PS2DvdPicture.aspect(of: "a") == 0)

        PS2DvdSetting.audioLanguage.value = 2
        precondition(PS2DvdSetting.soundLanguage == "de")
        PS2DvdSetting.autoAudio.value = 1
        precondition(PS2DvdSetting.soundLanguage == nil)
        PS2DvdSetting.autoAudio.value = 0
        PS2DvdSetting.audioLanguage.value = 6
        precondition(PS2DvdSetting.soundLanguage == nil && PS2DvdSetting.tvType.value == 0)

        precondition(News.credited("Thanks @alice and @bob-b, not me@mail.com, not github.com/@carol. @alice") == ["alice", "bob-b"])
        print("OK")
    }
}
enum News {
    %s
}
"""


def body(text, opening):
    return opening + block(text, opening).split(opening, 1)[-1]


class PS2ModeMedia(unittest.TestCase):
    def test_videos_and_notes(self):
        with tempfile.TemporaryDirectory() as folder:
            checks = Path(folder) / "Checks.swift"
            news = read(SWIFT / "PS2Mode/PS2News.swift")
            checks.write_text("import simd\n" + CHECKS % body(news, "nonisolated static func credited(_ notes: String) -> [String] {"), encoding="utf-8")
            ran = subprocess.run(["xcrun", "swiftc", "-D", "ARMSX2_PS2_MODE", "-O", "-assert-config", "Debug", "-enable-bare-slash-regex", "-o", folder + "/checks", str(checks),
                                  str(SWIFT / "PS2Mode/PS2DvdSettings.swift")], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stderr)
            ran = subprocess.run([folder + "/checks"], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])


if __name__ == "__main__":
    unittest.main()
