import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import block, read, swift


SIGNATURES = ["func setPadButton(", "func touchPadButton(", "func releaseHeldButtons()"]

STUBS = """
enum ARMSX2PadButton { case cross, L3 }
enum ARMSX2Bridge {
    nonisolated(unsafe) static var down: Set<ARMSX2PadButton> = []
    static func setPadButton(_ button: ARMSX2PadButton, pressed: Bool) {
        if pressed { down.insert(button) } else { down.remove(button) }
    }
}
"""

DRIVER = """
let pad = Pad()
func expect(_ down: Set<ARMSX2PadButton>, _ what: String) { if ARMSX2Bridge.down != down { print(what, ARMSX2Bridge.down) } }
func tap(_ button: ARMSX2PadButton, holds: Bool) {
    pad.touchPadButton(button, down: true, holds: holds)
    pad.touchPadButton(button, down: false, holds: holds)
}

tap(.cross, holds: false)
expect([], "a normal button stayed pressed")
tap(.cross, holds: true)
expect([.cross], "a tap did not keep it pressed")
// A stick tap also clicks L3 and lets go of it.
tap(.L3, holds: true)
pad.setPadButton(.L3, pressed: false)
expect([.cross, .L3], "something else let go of a held button")
tap(.L3, holds: true)
expect([.cross], "the second tap did not let go")
pad.releaseHeldButtons()
expect([], "a pause left it pressed")
tap(.cross, holds: true)
expect([.cross], "the first tap after a pause did not press")
"""


class PadTapToHoldTests(unittest.TestCase):
    def test_a_tap_holds_and_the_next_lets_go(self):
        source = read(swift("EmulatorBridge.swift"))
        held = next(line for line in source.splitlines() if "var heldButtons" in line)
        pad = "\n".join(["final class Pad {", "var muted = false", held, *[block(source, s) for s in SIGNATURES], "}"])
        with tempfile.TemporaryDirectory() as tmp:
            main, exe = Path(tmp) / "main.swift", Path(tmp) / "driver"
            main.write_text(STUBS + pad + DRIVER, encoding="utf-8")
            subprocess.run(["xcrun", "swiftc", str(main), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout, "")


if __name__ == "__main__":
    unittest.main()
