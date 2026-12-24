"""A keyboard plays after the gamepads, with the keys the Game Controller page lists."""

import re
import unittest

from ios_source import BRIDGE_DIR, RUNTIME_DIR, block, read, swift

KEYS = {"↑": "UP", "↓": "DOWN", "←": "LEFT", "→": "RIGHT", "↩": "RETURN", "⌫": "BACKSPACE"}
NAMES = {
    "D-Pad": ["UP", "DOWN", "LEFT", "RIGHT"],
    "Left Stick": ["L_UP", "L_LEFT", "L_DOWN", "L_RIGHT"],
    "Right Stick": ["R_UP", "R_LEFT", "R_DOWN", "R_RIGHT"],
}


class KeyboardPlay(unittest.TestCase):
    def test_the_gamepads_do_not_let_go_of_the_keys(self):
        pump = block(read(RUNTIME_DIR / "HostImpls.mm"), "void PumpMessagesOnCPUThread()\n    {")
        order = [pump.index(call) for call in
                 ("ARMSX2ApplyIOSGamepadInput(", "ARMSX2ApplyKeyboard(", "ARMSX2PressPadMacros(")]
        self.assertEqual(order, sorted(order))
        # A release and a press in one frame reach the game as a new press.
        gamepads = read(RUNTIME_DIR / "GamepadRefresh.mm")
        self.assertIn("ARMSX2KeyOrMacroHolds(ps2_button)", block(gamepads, "static bool ARMSX2HeldElsewhere("))
        self.assertEqual(gamepads.count("!ARMSX2HeldElsewhere("), 3)

    def test_the_page_lists_the_keys_that_play(self):
        played = dict(re.findall(r"\{SDL_SCANCODE_(\w+), PadDualshock2::Inputs::PAD_(\w+)\}",
                                 read(BRIDGE_DIR / "ARMSX2Bridge+Input.mm")))
        page = read(swift("GamepadSettingsView.swift")).split("private let keyboardKeys")[1].split("\n]")[0]
        listed = {}
        for keys, name in re.findall(r'\("(.+?)", "(.+?)"\)', page):
            if keys != "Esc":
                inputs = NAMES.get(name) or name.upper().split()
                listed.update(zip((KEYS.get(key, key) for key in keys.split()), inputs, strict=True))
        self.assertEqual(listed, played)


if __name__ == "__main__":
    unittest.main()
