import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import swift


SOURCES = ["PadDefaultLayout.swift", "PadLayoutStore.swift", "PadLayoutSnapshot.swift", "PadLayoutImportExport.swift"]

STUBS = """
import Foundation

enum ARMSX2Bridge {
    nonisolated(unsafe) static var ini: [String: Float] = [:]
    static func setINIFloat(_ section: String, key: String, value: Float) { ini[section + "/" + key] = value }
    static func getINIFloat(_ section: String, key: String, defaultValue: Float) -> Float { ini[section + "/" + key] ?? defaultValue }
}
@MainActor enum AppState { static let shared = (hingePresent: false, 0) }
enum Idiom { case pad, phone }
@MainActor enum UIDevice { static let current = (userInterfaceIdiom: Idiom.phone, 0) }
struct PadLayoutPreset {
    var displayName: String, snapshot: PadLayoutSnapshot, classSnapshots: [String: PadLayoutSnapshot]?
}
extension PadDeviceClass {
    static func classCopies(_ copies: [String: PadLayoutSnapshot]?) -> [String: PadLayoutSnapshot]? { copies }
}
"""

DRIVER = """
import SwiftUI

func report(_ ok: Bool, _ what: String) { if !ok { print(what) } }

func snapshot(_ portrait: [String: PadGroupPosition], _ landscape: [String: PadGroupPosition]) -> PadLayoutSnapshot {
    PadLayoutSnapshot(portrait: portrait, landscape: landscape, perButtonPortrait: [:], perButtonLandscape: [:], controlVisibility: [:])
}

/// Measured from the top right of a landscape window.
let corner = (pause: CGRect(x: -52, y: 8, width: 44, height: 44), noJIT: CGRect(x: -64, y: 52, width: 56, height: 28))

/// How far two touch areas reach into each other. Sticks are round.
func overlap(_ a: PadEditorControlGeometry, _ b: PadEditorControlGeometry) -> CGFloat {
    let dx = abs(a.center.x - b.center.x), dy = abs(a.center.y - b.center.y)
    switch (isStick(a.id), isStick(b.id)) {
    case (true, true): return (a.hitSize.width + b.hitSize.width) / 2 - hypot(dx, dy)
    case (false, false): return min((a.hitSize.width + b.hitSize.width) / 2 - dx, (a.hitSize.height + b.hitSize.height) / 2 - dy)
    default:
        let (stick, other) = isStick(a.id) ? (a, b) : (b, a)
        return stick.hitSize.width / 2 - hypot(max(0, dx - other.hitSize.width / 2), max(0, dy - other.hitSize.height / 2))
    }
}

func check(_ name: String, _ size: CGSize, side: CGFloat, landscape: Bool, scale: CGFloat, stick: CGFloat, _ layout: PadLayoutSnapshot) {
    // L3, R3 and the pressure button start hidden, and sit over a stick that Analog Stick Size has grown.
    let pieces = layout.controlGeometries(size: size, landscape: landscape, analogStickScale: stick, includeHidden: stick == 1)
    let screen = CGRect(x: side, y: 0, width: size.width - 2 * side, height: size.height).insetBy(dx: -0.01, dy: -0.01)
    report(landscape || layout.r1StandsClear(size: size, analogStickScale: stick), "\\(name): the face buttons take touches from R1")
    for (i, a) in pieces.enumerated() {
        var drawn = a.visibleFrame
        if isStick(a.id) { drawn.size.height += 18 * scale }
        report(screen.contains(drawn), "\\(name): \\(a.id) is off screen")
        for taken in landscape ? [corner.pause, corner.noJIT] : [] {
            report(!a.hitFrame.intersects(taken.offsetBy(dx: size.width, dy: 0)), "\\(name): \\(a.id) is under the pause button or No JIT")
        }
        for b in pieces[(i + 1)...] where PadLayoutStore.groupID(for: a.id) != PadLayoutStore.groupID(for: b.id) {
            report(overlap(a, b) < 0.01, "\\(name): \\(a.id) and \\(b.id) share touches")
        }
    }
}

for line in CommandLine.arguments[1].split(separator: "\\n") {
    let f = line.split(separator: ",").map(String.init), n = f[1...5].map { CGFloat(Double($0)!) }
    let (width, height, top, side, bottom) = (n[0], n[1], n[2], n[3], n[4]), landscape = width > height
    for stick in [0.8, 1, 1.6] as [CGFloat] {
        var size = CGSize(width: width, height: height)
        if !landscape {
            let deck = height - top
            size.height = deck - min(width * 3 / 4, deck * 0.6, deck - PadDefaultLayout.minimumDeckHeight(bottom: bottom))
        }
        let name = "\\(f[0]) \\(Int(width))x\\(Int(height)) stick \\(stick)"
        let pad = PadDefaultLayout(size: size, side: side, bottom: bottom, landscape: landscape, stickScale: stick)
        check(name, size, side: side, landscape: landscape, scale: pad.scale, stick: stick, snapshot(pad.positions, pad.positions))
        report(pad.scale >= CGFloat(Double(f[6])!), "\\(name): scale \\(pad.scale)")
    }
}

let old = snapshot(PadLayoutStore.oldPortrait, PadLayoutStore.oldLandscape)
let phone = CGSize(width: 844, height: 390)
var moved = snapshot([:], PadDefaultLayout(size: phone, side: 47, landscape: true, stickScale: 1).positions)
moved.landscape["l1"]!.x += 0.01
report(moved.reachesNoJITLabel(size: phone, analogStickScale: 1), "the No JIT label covers R2 after an edit")
report(!old.reachesNoJITLabel(size: phone, analogStickScale: 1), "the No JIT label moved in an old layout")
var wideR1 = old
wideR1.portrait["r1"]!.hitScaleY = 7
report(!wideR1.r1StandsClear(size: CGSize(width: 390, height: 500), analogStickScale: 1), "a tall R1 takes touches from the face buttons")
func followsDefault(_ s: PadLayoutSnapshot) -> Bool { s.isDefault(landscape: false) && s.isDefault(landscape: true) && s.book == nil }

var early = old
for id in PadLayoutStore.hiddenByDefault { early.portrait[id] = nil; early.landscape[id] = nil }
early.book = early.landscape
report(followsDefault(early.upgraded()), "an untouched old layout keeps its rows")

var edited = early
edited.portrait["cross"] = nil
edited.portrait["l1"]!.x += 0.01
let kept = edited.upgraded()
report(kept.portrait["l1"] == edited.portrait["l1"] && kept.portrait["r3"] == old.portrait["r3"], "an edited portrait layout changed")
report(kept.landscape == old.landscape && kept.book == old.landscape, "an edit in portrait changed landscape")
var hiding = old
hiding.controlVisibility["l1"] = false
report(hiding.upgraded() == hiding, "a layout with a hidden button changed")
var portraitOnly = kept
portraitOnly.landscape = [:]
report(portraitOnly.upgraded().isDefault(landscape: true), "an orientation on the default got rows")

MainActor.assumeIsolated {
    let store = PadLayoutStore()
    report(followsDefault(store.snapshot()), "a new install has rows")
    store.apply(snapshot: old)
    store.save()
    report(followsDefault(PadLayoutStore().snapshot()), "the old default in the INI keeps its rows")
    store.apply(snapshot: kept)
    store.save()
    report(PadLayoutStore().portrait["l1"]!.matches(kept.portrait["l1"]!), "an edited layout in the INI changed")
    store.resetAll()
    store.save()
    report(ARMSX2Bridge.ini.allSatisfy { $0.key.contains("ControlVisibility") || $0.value == -1 }, "a reset writes the default's numbers")
}
"""

# name, width, height, top, side, bottom, smallest scale. The second row of a device with a Home button or an iPad
# hides the status bar. The Duo plays PadPortraitFit in portrait.
SCREENS = """
SE 2/3,375,667,20,0,0,0
SE 2/3,375,667,0,0,0,0
SE 2/3,667,375,0,0,0,0
SE zoomed,320,568,20,0,0,0
SE zoomed,320,568,0,0,0,0
SE zoomed,568,320,0,0,0,0
12/13 mini,375,812,50,0,34,0
12/13 mini,812,375,0,50,0,0
XS/11 Pro,375,812,44,0,34,0
XS/11 Pro,812,375,0,44,0,0
6.1 zoomed,320,693,39,0,28,0
6.1 zoomed,693,320,0,39,0,0
Pro Max zoomed,375,812,53,0,29,0
Pro Max zoomed,812,375,0,53,0,0
12-14/16e/17e,390,844,47,0,34,1
12-14/16e/17e,844,390,0,47,0,1
14 Pro/15/16,393,852,59,0,34,1
14 Pro/15/16,852,393,0,59,0,1
16-18 Pro,402,874,62,0,34,1
16-18 Pro,874,402,0,62,0,1
XR/11,414,896,48,0,34,1
XR/11,896,414,0,48,0,1
XS Max,414,896,44,0,34,1
XS Max,896,414,0,44,0,1
Air,420,912,68,0,34,1
Air,912,420,0,68,0,1
12-14 Plus,428,926,47,0,34,1
12-14 Plus,926,428,0,47,0,1
14-16 Plus,430,932,59,0,34,1
14-16 Plus,932,430,0,59,0,1
Pro Max,440,956,62,0,34,1
Pro Max,956,440,0,62,0,1
Duo outer,678,466,0,0,0,1
Duo inner,951,669,0,0,0,1
mini 6/7,744,1133,24,0,20,0
mini 6/7,744,1133,0,0,20,0
mini 6/7,1133,744,0,0,0,1
mini A20,756,1158,24,0,20,0
mini A20,756,1158,0,0,20,0
mini A20,1158,756,0,0,0,1
mini 5/iPad 6,768,1024,24,0,20,0
mini 5/iPad 6,768,1024,0,0,20,0
mini 5/iPad 6,1024,768,0,0,0,1
iPad 7-9,810,1080,24,0,20,0
iPad 7-9,810,1080,0,0,20,0
iPad 7-9,1080,810,0,0,0,1
iPad 10/Air 11,820,1180,24,0,20,0
iPad 10/Air 11,820,1180,0,0,20,0
iPad 10/Air 11,1180,820,0,0,0,1
Pro 10.5,834,1112,24,0,20,0
Pro 10.5,834,1112,0,0,20,0
Pro 10.5,1112,834,0,0,0,1
Pro 11,834,1210,24,0,20,0
Pro 11,834,1210,0,0,20,0
Pro 11,1210,834,0,0,0,1
Air 13,1024,1366,24,0,20,0
Air 13,1024,1366,0,0,20,0
Air 13,1366,1024,0,0,0,1
Pro 13,1032,1376,24,0,20,0
Pro 13,1032,1376,0,0,20,0
Pro 13,1376,1032,0,0,0,1
half 11,590,820,24,0,20,0
third 11,375,820,24,0,20,0
half 13,683,1024,24,0,20,0
small window,500,500,24,0,20,0
wide window,900,500,0,0,0,0
"""


class PadDefaultLayoutTests(unittest.TestCase):
    maxDiff = None

    def test_default_fits_every_screen_and_old_layouts_upgrade(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "stubs.swift").write_text(STUBS, encoding="utf-8")
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", *[str(swift(name)) for name in SOURCES], str(build / "stubs.swift"),
                            str(build / "main.swift"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe), SCREENS.strip()], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
