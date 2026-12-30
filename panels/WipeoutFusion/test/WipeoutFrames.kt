// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of WipeoutFusion for the tests that go over all pages. */
internal object WipeoutFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.WipeoutFusion to listOf(
            arrayOf(Field.Event to 4),
            arrayOf(Field.Event to 4, Field.Lap to 0),
            arrayOf(Field.Event to 2, Field.Shown to 20, Field.LapRecord to 599999, Field.GoldTime to 100000),
            arrayOf(Field.Event to 9, Field.Shown to 2, Field.Level to 99, Field.Score to 99999999, Field.Factor to 16, Field.TimeLeft to 9999),
            *Array(6) {
                val time = it == 1 || it == 5
                arrayOf(Field.Event to 3, Field.Aim to it + 1, Field.AimCount to if (time) 100000 else 5, Field.Eliminated to 15, Field.Shown to if (time) 20 else if (it == 2) 22 else 23)
            },
        ).map { event ->
            frame(
                Field.Speed to 1149, Field.DialEnd to 1149, Field.Health to 100, Field.Capacity to 100, Field.Shown to 23, Field.Rank to 16, Field.Cars to 16,
                Field.Lap to 5, Field.Laps to 5, Field.LapTime to 599999, Field.LastLap to 599999, Field.BestLap to 599999, Field.Scene to 1, Field.Nearby to 1,
                Field.Pilot to 7, Field.Held to 5, Field.Clip to 99, *event,
            ).put(48, 599999, 599999, 599999)
        },
    )
}
