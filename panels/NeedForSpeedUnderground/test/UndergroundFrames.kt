// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Underground for the tests that go over all pages. */
internal object UndergroundFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Underground to listOf(
            frame(*nitrous, Field.Shown to 23, Field.Scene to 1003, Field.Nearby to 7, Field.Board to 6),
            frame(*nitrous, Field.Shown to 35, Field.Scene to 1301, Field.Nearby to 1, Field.Board to 6, Field.Score to 99999999),
            frame(*nitrous, Field.Shown to 22, Field.Laps to 0, Field.Lap to 99, Field.Scene to 1003),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1003),
            frame(*nitrous, Field.Shown to 7),
        ).onEach { v ->
            v.put(RoadSign.COURSE_AT, "A course with a long name 12")
            for (i in 0 until 6) v.put(28 + 6 * i, "Player 12345").put(32 + 6 * i, if (i == 3) 599999 else -599999, i / 5)
        },
    )
}
