# test_ios_pad_clear_spot.py — extra buttons and messages find a place clear of the pad's buttons
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, read, swift
from test_ios_pad_default_layout import SOURCES, STUBS

DRIVER = """
import SwiftUI

func frame(_ p: CGPoint, _ size: CGSize) -> CGRect {
    CGRect(x: p.x - size.width / 2, y: p.y - size.height / 2, width: size.width, height: size.height)
}
let area = CGRect(x: 0, y: 0, width: 400, height: 500), box = CGSize(width: 40, height: 40)

// Free where it is wanted, else as near as it gets, inside the area and off everything.
precondition(padClearSpot(near: CGPoint(x: 100, y: 100), size: box, in: area, taken: []) == CGPoint(x: 100, y: 100))
precondition(padClearSpot(near: CGPoint(x: -50, y: 900), size: box, in: area, taken: []) == CGPoint(x: 20, y: 480))
let block = CGRect(x: 80, y: 80, width: 60, height: 60)
let beside = padClearSpot(near: CGPoint(x: 90, y: 110), size: box, in: area, taken: [block])!
precondition(!frame(beside, box).insetBy(dx: 1, dy: 1).intersects(block) && beside.x <= 64 && abs(beside.y - 110) <= 4)
precondition(padClearSpot(near: .zero, size: box, in: area, taken: [area]) == nil)
precondition(padClearSpot(near: .zero, size: CGSize(width: 401, height: 10), in: area, taken: []) == nil)

func pad(_ shown: [String], _ rows: [String: PadGroupPosition] = [:]) -> PadLayoutSnapshot {
    PadLayoutSnapshot(portrait: rows, landscape: [:], perButtonPortrait: [:], perButtonLandscape: [:],
                      controlVisibility: Dictionary(uniqueKeysWithValues: shown.map { ($0, true) }))
}
func extras(_ layout: PadLayoutSnapshot, _ size: CGSize) -> [PadEditorControlGeometry] {
    layout.controlGeometries(size: size, landscape: size.width > size.height, analogStickScale: 1).filter { PadLayoutStore.isExtra($0.id) }
}
let every = PadShortcut.allCases.map(\\.id), deck = CGSize(width: 430, height: 551)
let shoulders = PadFixedAreas(controls: [CGRect(x: 0, y: 20, width: 190, height: 60), CGRect(x: 240, y: 20, width: 190, height: 60)],
                              screen: CGRect(x: 0, y: -300, width: 430, height: 310))

// All six come clear of the skin's buttons, its screen and each other, in both orientations.
for size in [deck, CGSize(width: 932, height: 430)] {
    let placed = extras(pad(every).placingExtras(size: size, landscape: size.width > size.height, around: shoulders), size)
    precondition(placed.count == every.count)
    for (index, button) in placed.enumerated() {
        let own = button.hitFrame.insetBy(dx: 1, dy: 1), others = placed[(index + 1)...].map(\\.hitFrame)
        precondition(CGRect(origin: .zero, size: size).contains(own), button.id)
        precondition(!(shoulders.controls + [shoulders.screen!] + others).contains(where: own.intersects), button.id)
    }
}

// A place the player chose stays, on top of a skin's button too, and the others keep off it.
let chosen = PadGroupPosition(x: 0.2, y: 0.09, scale: 1), kept = pad(every, ["fastforward": chosen]).placingExtras(size: deck, landscape: false, around: shoulders)
precondition(kept.portrait["fastforward"] == chosen && kept.landscape.isEmpty)

// Between two buttons 48 pt apart the touch area gives way before the button covers one.
let tight = PadFixedAreas(controls: [CGRect(x: 0, y: 0, width: 180, height: 551), CGRect(x: 228, y: 0, width: 202, height: 551)], screen: nil)
let narrow = extras(pad(["fastforward"]).placingExtras(size: deck, landscape: false, around: tight), deck)[0]
precondition(abs(narrow.hitSize.width - 44) < 0.01 && !tight.controls.contains(where: narrow.hitFrame.insetBy(dx: 1, dy: 1).intersects))

// With only the picture left it goes there, and with nothing left it keeps its usual place.
let onScreen = PadFixedAreas(controls: [CGRect(x: 0, y: 100, width: 430, height: 451)], screen: CGRect(x: 0, y: 0, width: 430, height: 100))
precondition(extras(pad(["fastforward"]).placingExtras(size: deck, landscape: false, around: onScreen), deck)[0].hitFrame.maxY <= 101)
let full = PadFixedAreas(controls: [CGRect(origin: .zero, size: deck)], screen: nil)
precondition(pad(["fastforward"]).placingExtras(size: deck, landscape: false, around: full) == pad(["fastforward"]))

// The Duo fits its portrait deck, which gives every button a row. Play and the editor still find the same clear spots.
let duo = CGSize(width: 400, height: 410), stored = pad(every)
let fit = PadPortraitFit(envelope: stored.portraitEnvelope(analogStickScale: 1), deck: duo, barBase: 0)!
let fitted = stored.fittedToPortraitDeck(fit, size: duo, analogStickScale: 1)
let usual = extras(fitted, duo).map(\\.hitFrame), onUsual = PadFixedAreas(controls: [usual[0]], screen: nil)
let inPlay = extras(fitted.placingExtras(size: duo, landscape: false, around: onUsual, unplaced: stored.unplacedExtras(landscape: false)), duo)
let inEditor = extras(stored.placingExtras(before: fit, size: duo, around: onUsual, analogStickScale: 1).fittedToPortraitDeck(fit, size: duo, analogStickScale: 1), duo)
for (play, editor) in zip(inPlay, inEditor) {
    precondition(!play.hitFrame.insetBy(dx: 1, dy: 1).intersects(usual[0]), play.id)
    precondition(hypot(play.center.x - editor.center.x, play.center.y - editor.center.y) < 1, play.id)
}
print("OK")
"""


class PadClearSpot(unittest.TestCase):
    def test_places(self):
        with tempfile.TemporaryDirectory() as temp:
            build = Path(temp)
            (build / "stubs.swift").write_text(STUBS)
            (build / "main.swift").write_text(DRIVER)
            sources = [str(swift(name)) for name in [*SOURCES, "PadClearSpot.swift"]]
            subprocess.run(["xcrun", "swiftc", *sources, str(build / "stubs.swift"), str(build / "main.swift"), "-o", str(build / "checks")], check=True)
            ran = subprocess.run([str(build / "checks")], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])

    def test_play_and_the_editor_place_them_alike(self):
        self.assertIn(".placingExtras(", read(swift("VirtualControllerView.swift")))
        self.assertIn(".placingExtras(", block(read(swift("PadEditor.swift")), "var renderSnapshot: PadLayoutSnapshot {"))

    def test_the_message_in_play_keeps_off_the_pad(self):
        game = read(SWIFT / "Gameplay/GameScreenView.swift")
        self.assertEqual(game.count("pad?.frames("), 2)
        self.assertIn("if !showsToastOverGame {", game)
        self.assertIn("padClearSpot(", read(SWIFT / "Gameplay/GameScreenToasts.swift"))


if __name__ == "__main__":
    unittest.main()
