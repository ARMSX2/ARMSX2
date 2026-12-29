import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import RUNTIME_DIR, bridge_text


DRIVER = r"""
#include "PadMacroPlayer.h"
#include <iostream>

static std::string Play(PadMacroPlayer& player, int polls, double poll_ms = 1000.0 / 60)
{
	std::string out;
	for (int i = 0; i < polls; i++)
		out += static_cast<char>('0' + player.Poll(poll_ms).buttons);
	return out;
}

static PadMacroPlayer::Phase Hold(uint32_t buttons, double ms, uint32_t sticks = PadMacroInput::CENTRED)
{
	return {{buttons, sticks}, ms, ms};
}

int main()
{
	PadMacroPlayer player;
	player.Start("cross", {Hold(1, 33), Hold(0, 66)}, 0);
	std::cout << Play(player, 12) << "\n";
	player.Start("cross", {Hold(1, 1), Hold(0, 1)}, 3);
	std::cout << Play(player, 8) << " " << player.IsPlaying() << "\n";

	player.Start("a", {Hold(1, 40), Hold(0, 60)}, 0);
	std::string line = Play(player, 600);
	int presses = line[0] == '1';
	for (size_t i = 1; i < line.size(); i++)
		presses += line[i - 1] == '0' && line[i] == '1';
	std::cout << presses << "\n";

	player.Start("b", {Hold(2, 1000)}, 0);
	player.Stop("a");
	std::cout << Play(player, 2) << player.IsPlaying("a") << player.IsPlaying("b") << "\n";
	player.StopAll();

	player.Start("random", {Hold(1, 17), {{}, 17, 170}}, 0);
	line = Play(player, 6000) + "1";
	size_t shortest = 99, longest = 0;
	for (size_t from = line.find('0'); from != std::string::npos; from = line.find('0', line.find('1', from)))
	{
		const size_t length = line.find('1', from) - from;
		shortest = std::min(shortest, length);
		longest = std::max(longest, length);
	}
	std::cout << (shortest <= 2) << (longest >= 9 && longest <= 11) << "\n";
	player.StopAll();

	player.Start("left", {Hold(0, 100, 0x7f7f7fffu)}, 1);
	player.Start("right", {Hold(0, 100, 0x007f7f7fu)}, 1);
	std::cout << std::hex << player.Poll(1000.0 / 60).sticks << std::dec << "\n";
	player.StopAll();

	std::cout << std::hex << PadMacroInput::GiveBack(0x7f7f007f, 0x7f7f007f, 0x7f7f7f7f) << " "
			  << PadMacroInput::GiveBack(0x40ff007f, 0x7f7f007f, 0x7f7f7f7f) << " "
			  << PadMacroInput::GiveBack(0x7f7f1234, 0x7f7f007f, 0x7f7f7f7f) << std::dec << "\n";

	const double poll = 1000.0 / 59.94;
	const uint32_t taken[] = {0, 0, 1, 1, 1, 0, 3, 2, 2, 2, 2, 0, 1};
	PadMacroRecorder recorder;
	recorder.Start(poll * 13.5, 99);
	line.clear();
	for (uint32_t buttons : taken)
	{
		line += static_cast<char>('0' + buttons);
		recorder.Add({buttons, 0x7f7f7f7fu + buttons}, poll);
	}
	player.Start("take", recorder.Phases(), 1);
	std::cout << (Play(player, 13, poll) == line) << recorder.Phases().size() << recorder.Add({}, poll) << player.IsPlaying() << "\n";

	recorder.Start(1000, 3);
	for (uint32_t x : {0x80u, 0xffu, 0xf8u, 0xf0u, 0xe0u})
		std::cout << recorder.Add({0, 0x7f7f7f00u | x}, 10);
	std::cout << std::hex;
	for (const PadMacroPlayer::Phase& phase : recorder.Phases())
		std::cout << " " << phase.input.sticks << ":" << std::dec << phase.min_ms << std::hex;
	std::cout << "\n";
}
"""


class PadMacroPlayerTests(unittest.TestCase):
    def test_patterns_in_game_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.cpp").write_text(DRIVER, encoding="utf-8")
            exe = Path(tmp) / "driver"
            subprocess.run(["c++", "-std=c++20", "-I", str(RUNTIME_DIR), str(Path(tmp) / "main.cpp"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
        # One line per pattern in main.cpp.
        self.assertEqual(out.stdout.split("\n")[:-1], ["110000110000", "10101000 0", "100", "2201", "11", "7f7fff", "7f7f7f7f 40ff7f7f 7f7f1234", "1701", "11111 7f7f7f7f:10 7f7f7fff:30 7f7f7fe0:10"])
        self.assertIn("PadMacroInput::GiveBack(", bridge_text())


if __name__ == "__main__":
    unittest.main()
