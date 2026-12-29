# test_ios_ps2_mode_film_times.py — a film goes on, picture and sound together, where its file's clock jumps
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import BRIDGE_DIR

CHECK = r"""
#include "ARMSX2FilmTimes.h"
#include <cstdio>
#include <initializer_list>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); failed = 1; } } while (0)

int main()
{
    int failed = 0;
    constexpr auto V = FilmTimes::Video, S = FilmTimes::Sound;
    for (const int64_t jump : {-9000LL, -20000LL, 95443717LL})
    {
        FilmTimes t;
        t.canJump = true;
        CHECK(t.Smooth(0, V) == 0 && t.Smooth(15, S) == 15);
        CHECK(t.Smooth(9000, V) == 9000 && t.Smooth(9500, S) == 9500);
        CHECK(t.Smooth(18000, V) == 18000 && t.Smooth(18010, S) == 18010);
        // The picture jumps first. The old part's last sound still comes at its own time.
        const int64_t first = t.Smooth(18040 + jump, V);
        CHECK(first == 18000);
        CHECK(t.Smooth(18030, S) == 18030);
        // Then the sound, by the same: the two are as far apart as in the file.
        CHECK(t.Smooth(18060 + jump, S) == first + 20);
        CHECK(t.Smooth(18080 + jump, V) == first + 40);
    }

    // After a seek the file's own times count, unless the place found is in another part.
    FilmTimes t;
    t.canJump = true;
    t.Seek(300000);
    CHECK(t.Smooth(296000, V) == 296000 && t.Smooth(304000, V) == 304000);
    t.Seek(300000);
    CHECK(t.Smooth(40000, V) == 300000 && t.Smooth(40020, S) == 300020);
    // Found by its place in the file, its clock never counts, however near it is.
    t.Seek(12000, false);
    CHECK(t.Smooth(7000, V) == 12000 && t.Smooth(7020, S) == 12020);

    // Elsewhere a gap is a gap, and no time is no time.
    FilmTimes still;
    CHECK(still.Smooth(0, S) == 0 && still.Smooth(60000, S) == 60000 && still.Smooth(FilmTimes::NONE, S) == FilmTimes::NONE);
    return failed;
}
"""


class FilmTimesTests(unittest.TestCase):
    def test_a_jump_in_the_clock_does_not_show(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder, "check.cpp"), Path(folder, "check")
            source.write_text(CHECK)
            subprocess.run(["xcrun", "clang++", "-std=c++20", "-Wall", "-Werror", "-I", BRIDGE_DIR, source, "-o", program], check=True)
            ran = subprocess.run([program], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (0, ""))


if __name__ == "__main__":
    unittest.main()
