// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of JakX for the tests that go over all pages. */
internal object JakXFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.JakX to listOf(
            arrayOf(Field.Event to 1, Field.Shown to 135, Field.Nearby to 6),
            arrayOf(Field.Event to 5, Field.Shown to 772, Field.Nearby to 6),
            arrayOf(Field.Event to 18, Field.Shown to 0, Field.Nearby to 1),
            arrayOf(Field.Event to 8, Field.Shown to 4, Field.Nearby to 1, Field.Aim to 5, Field.Medal to 2, Field.Score to 99999, Field.AimCount to 99999),
            arrayOf(Field.Event to 2, Field.Shown to 38, Field.Nearby to 2, Field.Aim to 1, Field.AimCount to 99999),
            arrayOf(Field.Event to 3, Field.Shown to 6, Field.Nearby to 1, Field.Aim to 2, Field.AimCount to 5999, Field.Medal to 1),
            arrayOf(Field.Event to 11, Field.Shown to 1060, Field.Nearby to 1, Field.Aim to 4, Field.AimCount to 999, Field.Lap to 99, Field.Laps to 0),
        ).map { event ->
            frame(
                Field.Rank to 6, Field.Cars to 6, Field.Lap to 99, Field.Laps to 99, Field.LapTime to 5999999, Field.Score to 9999999, Field.Health to 1000,
                Field.Boost to 1000, Field.DarkEco to 1000, Field.Held to 3, Field.Clip to 99, Field.Equipped to 13, Field.Reserve to 99, *event,
            ).also { v ->
                for (i in 0 until v[Field.Nearby]) v.put(6 * i, -1, i + 1 or (if (i == 5) 0x400 else 0), 99999, 0x57575757, 0x57575757, 0x57575757)
            }
        },
    )
}
