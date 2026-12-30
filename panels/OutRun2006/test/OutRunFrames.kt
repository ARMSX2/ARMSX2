// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of OutRun2006 for the tests that go over all pages. */
internal object OutRunFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.OutRun2006 to listOf(
            arrayOf(Field.Event to 1, Field.Score to 99999999, Field.Laps to 15),
            arrayOf(Field.Event to 2, Field.Score to -1, Field.Orbs to 9999, Field.Pilot to 1, Field.Laps to 15),
            arrayOf(Field.Event to 6, Field.Score to -1, Field.Laps to 6, Field.Covered to 0, Field.Foe to 1000, Field.Aim to 1),
            arrayOf(Field.Event to 6, Field.Score to 9999999, Field.AimCount to 9999999, Field.Laps to 6, Field.Covered to 1000, Field.Foe to 1000, Field.Aim to 2),
            arrayOf(Field.Event to 5, Field.Score to -1, Field.Orbs to 9999, Field.Pilot to 0, Field.Laps to 0, Field.Scene to 0),
            arrayOf(Field.Event to 7, Field.Score to -1, Field.Laps to 15),
        ).map { drive ->
            frame(
                Field.AimCount to -1, Field.Aim to -1, Field.Orbs to -1, Field.Pilot to -1, Field.Covered to -1, Field.Foe to -1, Field.Speed to 388,
                Field.Gear to 6, Field.DialEnd to 6, Field.Revs to 10000, Field.TimeLeft to 160, Field.LapTime to 5999999, Field.Rank to 6, Field.Cars to 6,
                Field.Lap to 5, Field.Room to 14, Field.Scene to 1, *drive,
            ).also { v ->
                var i = 0
                for (row in 0 until 5) for (column in 0..row) {
                    v.put(i, (row shl 5) or (column shl 9) or ((if (row < 4) i + row + 1 else 15) shl 13) or ((if (row < 4) i + row + 2 else 15) shl 17))
                    i++
                }
                v.put(15, 0, 0x7fff7fff, -65536, 65535, 0x40004000, -1)
                v.put(21, 9999, 9999, -9999, 9999, 9999)
            }
        },
    )
}
