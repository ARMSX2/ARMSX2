"""Eight directions on the touch D-pad, at any distance from its middle."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import read, swift

HEAD = "private func compositeDPadResolve("
STUBS = """
import Foundation

enum ARMSX2PadButton: String { case up, down, left, right }
struct CompositeDPadFaceInfo {
    let button: ARMSX2PadButton
    let center: CGPoint
    var baseSize: CGFloat = 0.42 * 110
    var hitScaleX: CGFloat = 1
    var hitScaleY: CGFloat = 1
}
enum PadLayoutMetrics {
    static func touchLength(baseLength: CGFloat, hitScale: CGFloat) -> CGFloat { max(baseLength, 44) * hitScale }
}
"""
DRIVER = """
let middle = CGPoint(x: 200, y: 300)
let step: CGFloat = 0.29 * 110
let faces: [CompositeDPadFaceInfo] = [
    .init(button: .up, center: CGPoint(x: 200, y: 300 - step)), .init(button: .down, center: CGPoint(x: 200, y: 300 + step)),
    .init(button: .left, center: CGPoint(x: 200 - step, y: 300)), .init(button: .right, center: CGPoint(x: 200 + step, y: 300))
]
for radius in [30.0, 40, 55, 70] {
    print(stride(from: 0.0, to: 360, by: 45).map { degrees -> String in
        let a = degrees * .pi / 180
        let hit = compositeDPadResolve(offset: CGPoint(x: radius * cos(a), y: -radius * sin(a)), centroid: middle, deadzone: 13, faces: faces)
        return hit.map(\\.rawValue).sorted().joined(separator: "+")
    }.joined(separator: " "))
}
for degrees in [20.0, 32, 58, 70] {
    let a = degrees * .pi / 180
    print(compositeDPadResolve(offset: CGPoint(x: 55 * cos(a), y: -55 * sin(a)), centroid: middle, deadzone: 13, faces: faces).count)
}
print(compositeDPadResolve(offset: CGPoint(x: 5, y: 5), centroid: middle, deadzone: 13, faces: faces).count)
// Arrows a player moved: a press on one arrow stays that arrow.
for centers in [[(50.0, 0.0), (150, 0), (-150, 0), (-50, 0)], [(60, 70), (0, 20), (-55, 0), (50, 0)]] {
    let buttons: [ARMSX2PadButton] = [.up, .down, .left, .right]
    let moved = zip(buttons, centers).map { CompositeDPadFaceInfo(button: $0, center: CGPoint(x: $1.0, y: $1.1)) }
    let mean = CGPoint(x: centers.map(\\.0).reduce(0, +) / 4, y: centers.map(\\.1).reduce(0, +) / 4)
    print(moved.map { face in
        compositeDPadResolve(offset: CGPoint(x: face.center.x - mean.x, y: face.center.y - mean.y), centroid: mean, deadzone: 3, faces: moved)
            .map(\\.rawValue).sorted().joined(separator: "+")
    }.joined(separator: " "))
}
"""


class DPadDiagonals(unittest.TestCase):
    def test_eight_directions(self):
        source = read(swift("CompositeControls.swift"))
        start = source.index(HEAD)
        resolve = source[start:source.index("\n}\n", start) + 3]
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp) / "main.swift"
            main.write_text(STUBS + resolve + DRIVER, encoding="utf-8")
            exe = Path(tmp) / "dpad"
            subprocess.run(["xcrun", "swiftc", str(main), "-o", str(exe)], check=True, capture_output=True, text=True)
            lines = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.split("\n")
        self.assertEqual(lines[:4], ["right right+up up left+up left down+left down down+right"] * 4)
        self.assertEqual(lines[4:9], ["1", "2", "2", "1", "0"])
        self.assertEqual(lines[9:11], ["up down left right"] * 2)


if __name__ == "__main__":
    unittest.main()
