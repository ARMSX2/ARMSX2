"""Each kind of controller keeps its own button mapping and starts from the one everybody had before."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import BRIDGE_DIR, RUNTIME_DIR, read


DRIVER = r"""
#include "GamepadLayouts.h"
#include <cstdio>

static const GamepadLayout DEFAULTS{11, 12, 13, 14, 0, 1, 2, 3, 9, 10, 100, 101, 6, 4, 7, 8, -1};
static const std::string SONY = GamepadLayouts::Key("DualSense Wireless Controller");
static const std::string XBOX = GamepadLayouts::Key("Xbox Wireless Controller");

static void Print(const GamepadLayouts& layouts, const std::string& key)
{
	std::printf("%s\n", GamepadLayouts::Text(layouts.Get(key)).c_str());
}

int main()
{
	// The mapping from before, with Cross and Circle swapped, reaches every kind.
	GamepadLayouts layouts(DEFAULTS);
	GamepadLayout before = DEFAULTS;
	std::swap(before[4], before[5]);
	layouts.Set("", before);
	Print(layouts, SONY);
	Print(layouts, XBOX);

	// Cross on L2 and L2 on Cross, for one kind only.
	GamepadLayout sony = layouts.Get(SONY);
	sony[4] = 100;
	sony[10] = 0;
	layouts.Set(SONY, sony);
	Print(layouts, SONY);
	Print(layouts, XBOX);

	// The next start of the app.
	GamepadLayouts next(DEFAULTS);
	next.Set("", before);
	next.Set(SONY, GamepadLayouts::Parse(GamepadLayouts::Text(sony).c_str(), before));
	Print(next, SONY);
	Print(next, XBOX);

	// Default for one kind, then for all.
	next.Set(XBOX, next.Defaults());
	Print(next, SONY);
	Print(next, XBOX);
	next.Reset();
	Print(next, SONY);

	// A short or damaged line keeps the rest.
	std::printf("%s\n", GamepadLayouts::Text(GamepadLayouts::Parse("7 -1 x 5", DEFAULTS)).c_str());
	std::printf("%s\n", GamepadLayouts::Text(GamepadLayouts::Parse("", DEFAULTS)).c_str());
	std::printf("%s|%s|%s\n", GamepadLayouts::Key("[Pad] a=b;c#d\n").c_str(), GamepadLayouts::Key("手柄 é").c_str(),
		GamepadLayouts::Key(nullptr).c_str());
}
"""

DEFAULTS = "11 12 13 14 0 1 2 3 9 10 100 101 6 4 7 8 -1"
BEFORE = "11 12 13 14 1 0 2 3 9 10 100 101 6 4 7 8 -1"
SONY = "11 12 13 14 100 0 2 3 9 10 0 101 6 4 7 8 -1"


class GamepadLayoutsTests(unittest.TestCase):
    def test_carry_over_switch_save_and_reset(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.cpp").write_text(DRIVER, encoding="utf-8")
            exe = Path(tmp) / "driver"
            subprocess.run(["c++", "-std=c++20", "-I", str(RUNTIME_DIR), str(Path(tmp) / "main.cpp"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(out, [
            BEFORE, BEFORE,
            SONY, BEFORE,
            SONY, BEFORE,
            SONY, DEFAULTS,
            DEFAULTS,
            "7 -1 13 14 0 1 2 3 9 10 100 101 6 4 7 8 -1", DEFAULTS,
            "_Pad_ a_b_c_d_|手柄 é|",
        ])

    def test_the_section_it_saves_is_the_one_it_loads_and_resets(self):
        bridge = read(BRIDGE_DIR / "ARMSX2Bridge+Input.mm")
        self.assertIn('SetBaseStringSettingValue("ARMSX2iOS/GamepadLayouts"', bridge)
        for section in ("GamepadMapping", "GamepadLayouts"):
            self.assertIn('RemoveSection("ARMSX2iOS/%s")' % section, bridge)
            self.assertRegex(read(RUNTIME_DIR / "SceneDelegate.mm"), r'Get(Int|KeyValue)\w+\("ARMSX2iOS/%s"' % section)

    def test_each_connected_controller_plays_with_its_own(self):
        refresh = read(RUNTIME_DIR / "GamepadRefresh.mm")
        apply = refresh[refresh.index("void ARMSX2ApplyIOSGamepadInput("):]
        self.assertIn("s_gamepadLayouts.Get(GamepadLayouts::Key(SDL_GetGamepadName(gamepad)))", apply)
        self.assertEqual(len(re.findall(r"= layout\[", apply)), 2)


if __name__ == "__main__":
    unittest.main()
