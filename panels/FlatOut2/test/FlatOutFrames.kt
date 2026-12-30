// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of FlatOut2 for the tests that go over all pages. */
internal object FlatOutFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.FlatOut2 to listOf(
            arrayOf(Field.Event to 0, Field.Lap to 10, Field.Laps to 10),
            arrayOf(Field.Event to 0, Field.Lap to 10, Field.Laps to 10, Field.Scene to 0),
            arrayOf(Field.Event to 3, Field.TimeLeft to 60000),
            arrayOf(Field.Event to 2, Field.Aim to 2, Field.Score to 9999999, Field.Lap to 1, Field.Laps to 10),
            arrayOf(Field.Event to 2, Field.Aim to 9, Field.Score to 9999999, Field.Lap to 10, Field.Laps to 10),
        ).map { event ->
            frame(
                Field.Speed to 388, Field.Gear to 6, Field.Revs to 10000, Field.Nitrous to 1000, Field.Rank to 8, Field.Cars to 8, Field.Scene to 1,
                Field.Dial to 80, *event,
            ).also { v ->
                val results = v.values[Field.Lap.ordinal] > 1 && v.values[Field.Event.ordinal] == 2
                for (i in 0 until 8) {
                    v.put(7 * i, "SOFIA MARTINEZ W")
                    v.put(7 * i + 4, if (results) 9999999 else if (v.values[Field.Event.ordinal] == 2) -1 else i * 0x20002000)
                    v.put(7 * i + 5, if (results) 9999999 else if (v.values[Field.Event.ordinal] == 2) -1 else 0x7f7f7f00 or (i * 14))
                    v.put(7 * i + 6, (if (i == 4) 1 else if (i == 5) 2 else 8) or (i shl 8) or (i shl 12))
                }
            }
        },
    )
}
