"""A trigger on L2 or R2 keeps its travel; on any other button it must not tap by itself near the press point."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import RUNTIME_DIR, read


DRIVER = r"""
#include "GamepadTrigger.h"
#include <cstdio>
#include <initializer_list>

int main()
{
	// Saved in the settings file.
	std::printf("%d %d", GAMEPAD_LEFT_TRIGGER, GAMEPAD_RIGHT_TRIGGER);
	for (int button : {9, 10, 11, 12})
		std::printf(" %s", GamepadMappingKey(button).c_str());
	std::printf("\n");
	GamepadTrigger trigger;
	for (float pull : {0.0f, 0.08f, 0.2f, 0.45f, 0.55f, 0.45f, 0.55f, 0.3f, 0.45f, 1.0f, 0.0f})
	{
		trigger.Update(pull);
		std::printf("%.2f/%.0f ", trigger.Value(true), trigger.Value(false));
	}
}
"""


class GamepadTriggerTests(unittest.TestCase):
    def test_travel_and_press_point(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.cpp").write_text(DRIVER, encoding="utf-8")
            exe = Path(tmp) / "driver"
            subprocess.run(["c++", "-std=c++20", "-I", str(RUNTIME_DIR), str(Path(tmp) / "main.cpp"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(out[0], "100 101 Button9 Trigger10 Trigger11 Button12")
        self.assertEqual(out[1].split(), [
            "0.00/0", "0.00/0", "0.20/0", "0.45/0", "0.55/1", "0.45/1", "0.55/1", "0.30/0", "0.45/0", "1.00/1", "0.00/0"])
        self.assertIn("GamepadMappingKey(i)", read(RUNTIME_DIR / "SceneDelegate.mm"))


if __name__ == "__main__":
    unittest.main()
