// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Stuntman for the tests that go over all pages. */
internal object StuntmanFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Stuntman to listOf(1, 10, 11, 24).map { stunts ->
            frame(
                Field.Scene to if (stunts == 1) 8 else 6, Field.Level to 5, Field.Speed to 999, Field.Throttle to 1000, Field.LapTime to 5999990, Field.Shown to 7,
                Field.TimeLeft to 5999, Field.Score to 100, Field.StuntmanNeeded to 90, Field.StuntmanStunts to stunts, Field.StuntmanSign to (0x100 or (1 shl 18)),
            ).put(0, *IntArray(stunts) { (100 / stunts) or (it + 1 shl 8) or (it % 4 shl 18) }).put(32, "Moving Car Lorry Jump Again And")
        } + listOf(1, 2, 3, 0).map { test ->
            frame(
                Field.Scene to if (test == 0) 13 else 12, Field.Level to 7, Field.Speed to 999, Field.LapTime to 5999990, Field.BestLap to if (test == 3) 5999990 else 0,
                Field.Shown to 3, Field.TimeLeft to 5999, Field.Event to test, Field.Gate to 999, Field.Gates to 999, Field.Lap to 99, Field.Laps to 99,
                Field.StuntmanPenalty to 999, Field.StuntmanLap to 5999990,
            )
        },
    )
}
