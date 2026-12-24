"""A shortcut that starts with Start needs Start held first, so L2 + Start in a game stays a pause."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import read, swift


# Just enough of Apple's framework for the real file to compile and read buttons.
PADS = """import Foundation
final class GCButton { var isPressed = false }
final class GCDpad { let up = GCButton(), down = GCButton(), left = GCButton(), right = GCButton() }
final class GCExtendedGamepad {
    let buttonA = GCButton(), buttonB = GCButton(), buttonX = GCButton(), buttonY = GCButton()
    let buttonMenu = GCButton(), leftShoulder = GCButton(), rightShoulder = GCButton()
    let leftTrigger = GCButton(), rightTrigger = GCButton(), dpad = GCDpad()
    let buttonOptions: GCButton? = GCButton()
    let leftThumbstickButton: GCButton? = GCButton(), rightThumbstickButton: GCButton? = GCButton()
}
"""

DRIVER = """
let pad = GCExtendedGamepad()
var order = ControllerMacroPressOrder()

func press(_ steps: [([GCButton], Bool)]) {
    for (buttons, down) in steps {
        for button in buttons { button.isPressed = down }
        order.update(from: pad)
    }
}
func expect(_ action: ControllerMacroAction, _ want: Bool, _ what: String) {
    if order.completes(action.defaultBinding) != want { print(what) }
}

let start = pad.buttonMenu, select = pad.buttonOptions!, l2 = pad.leftTrigger
press([([start], true)])
expect(.loadGameState, false, "Start alone")
press([([l2], true)])
expect(.loadGameState, true, "Start, then L2")
press([([l2], false), ([l2], true)])
expect(.loadGameState, true, "L2 again with Start still down")

press([([start], false), ([start], true)])
expect(.loadGameState, false, "Start pressed while L2 is held")
press([([pad.dpad.up], true)])
expect(.loadGameState, false, "a third button changes nothing for L2")
expect(.enableFastForward, true, "Start, then D-pad up")

press([([start, l2, pad.dpad.up], false), ([start, l2], true)])
expect(.loadGameState, true, "both in one reading")

press([([start, l2], false), ([start], true), ([select], true)])
expect(.quickMenu, true, "Start, then Select")
press([([start, select], false), ([select], true), ([start], true)])
expect(.quickMenu, true, "Select, then Start")
"""


class MacroPressOrder(unittest.TestCase):
    def test_start_has_to_be_first(self):
        source = read(swift("ControllerMacroAction.swift"))
        framework = "@preconcurrency import GameController\n"
        self.assertIn(framework, source)
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "Macros.swift").write_text(source.replace(framework, PADS), encoding="utf-8")
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", str(build / "Macros.swift"), str(build / "main.swift"),
                            "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
