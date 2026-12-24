"""A mapping row opened with the controller must not take the press that opened it."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import RUNTIME_DIR


DRIVER = r"""
#include "GamepadCapture.h"
#include <cstdio>
#include <initializer_list>

static GamepadCapture capture;

// What the row gets when these buttons come in from one controller, -1 for all up.
static int Feed(uint32_t source, std::initializer_list<int> buttons)
{
	for (int button : buttons)
		capture.Poll(source, button);
	return capture.Take();
}

int main()
{
	capture.Start();
	capture.Listen(0);
	capture.Listen(1);
	std::printf("%d ", Feed(0, {0, 0}));
	std::printf("%d ", Feed(1, {-1}));
	std::printf("%d ", Feed(0, {0}));
	std::printf("%d ", Feed(1, {3}));
	std::printf("%d ", Feed(0, {-1, 1}));

	// The next row starts over, also when the last press was never read.
	capture.Poll(0, 1);
	capture.Start();
	capture.Listen(0);
	capture.Listen(1);
	std::printf("%d ", Feed(0, {1}));
	std::printf("%d ", Feed(0, {-1, 0}));

	// Only the kind of controller the page shows.
	capture.Start();
	capture.Listen(1);
	std::printf("%d ", Feed(0, {-1, 5}));
	std::printf("%d", Feed(1, {-1, 6}));
}
"""


class GamepadCaptureTests(unittest.TestCase):
    def test_only_a_press_after_a_release_counts(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.cpp").write_text(DRIVER, encoding="utf-8")
            exe = Path(tmp) / "driver"
            subprocess.run(["c++", "-std=c++20", "-I", str(RUNTIME_DIR), str(Path(tmp) / "main.cpp"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout, "-1 -1 -1 3 1 -1 0 -1 6")


if __name__ == "__main__":
    unittest.main()
