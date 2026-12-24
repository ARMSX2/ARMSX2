import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import block, read, swift
from test_ios_pad_default_layout import SCREENS, SOURCES, STUBS

RESOLVER = ["struct CompositeFaceButtonInfo", "func compositeFaceResolve("]

BUTTONS = """
enum ARMSX2PadButton { case triangle, circle, cross, square }
enum Color { case red }
"""

DRIVER = """
let ring: [(id: String, button: ARMSX2PadButton)] = [("triangle", .triangle), ("circle", .circle), ("cross", .cross), ("square", .square)]

func check(_ name: String, _ size: CGSize, landscape: Bool, _ layout: PadLayoutSnapshot) {
    let faces = ring.map { entry in
        let p = layout.perButtonPosition(for: entry.id, landscape: landscape, areaW: size.width, areaH: size.height)
        return CompositeFaceButtonInfo(button: entry.button, symbol: "", color: .red, center: CGPoint(x: p.x * size.width, y: p.y * size.height),
                                       baseSize: VirtualPadButtonOffset.actionButtonSize, visibleScaleX: p.scaleX, visibleScaleY: p.scaleY,
                                       hitScaleX: p.hitScaleX, hitScaleY: p.hitScaleY)
    }
    let middle = CGPoint(x: faces.map(\\.center.x).reduce(0, +) / 4, y: faces.map(\\.center.y).reduce(0, +) / 4)
    func press(_ x: CGFloat, _ y: CGFloat) -> Set<ARMSX2PadButton> {
        compositeFaceResolve(offset: CGPoint(x: x - middle.x, y: y - middle.y), centroid: middle, faces: faces)
    }
    if !press(middle.x, middle.y).isEmpty { print(name, "the middle presses something") }
    for (i, a) in faces.enumerated() {
        let b = faces[(i + 1) % 4]
        // A thumb rolling from one button to the next.
        var seen: [Set<ARMSX2PadButton>] = []
        for step in 0...60 {
            let t = CGFloat(step) / 60, now = press(a.center.x + (b.center.x - a.center.x) * t, a.center.y + (b.center.y - a.center.y) * t)
            if seen.last != now { seen.append(now) }
        }
        if seen != [[a.button], [a.button, b.button], [b.button]] { print(name, a.button, "to", b.button, "pressed", seen) }
    }
}

for line in CommandLine.arguments[1].split(separator: "\\n") {
    let n = line.split(separator: ",")[1...5].map { CGFloat(Double($0)!) }, landscape = n[0] > n[1]
    let size = CGSize(width: n[0], height: landscape ? n[1] : n[1] - n[2] - n[0] * 3 / 4)
    for (name, rows) in [
        ("built-in", PadDefaultLayout(size: size, side: n[3], bottom: n[4], landscape: landscape, stickScale: 1).positions),
        ("old", landscape ? PadLayoutStore.oldLandscape : PadLayoutStore.oldPortrait),
    ] {
        check("\\(name) \\(line)", size, landscape: landscape,
              PadLayoutSnapshot(portrait: rows, landscape: rows, perButtonPortrait: [:], perButtonLandscape: [:], controlVisibility: [:]))
    }
}
"""


class PadFaceCombos(unittest.TestCase):
    maxDiff = None

    def test_between_two_buttons_presses_both_on_every_screen(self):
        source = read(swift("CompositeControls.swift"))
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            for name in SOURCES:
                (build / name).write_text(read(swift(name)).replace("import SwiftUI", "import Foundation\nimport Observation\n#if canImport(CoreGraphics)\nimport CoreGraphics\n#endif"), encoding="utf-8")
            (build / "stubs.swift").write_text(STUBS + BUTTONS, encoding="utf-8")
            (build / "main.swift").write_text("\n".join(["import Foundation", *[block(source, s) for s in RESOLVER], DRIVER]), encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", *map(str, build.glob("*.swift")), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe), SCREENS.strip()], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
