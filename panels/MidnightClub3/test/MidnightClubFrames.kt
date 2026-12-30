// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of MidnightClub3, MidnightClub3Later, MidnightClub3Remix, MidnightClub3RemixEurope for the tests that go over all pages. */
internal object MidnightClubFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.MidnightClub3 to listOf(
            arrayOf(Field.Money to 99999999, Field.Style to 2, Field.Special to 5),
            arrayOf(Field.Money to 99999999, Field.Chase to 1, Field.Police to 12, Field.Nearby to 7),
            arrayOf(Field.Event to 4, Field.Shown to 5, Field.Gate to 10, Field.Gates to 32, Field.Board to 6),
            arrayOf(Field.Event to 7, Field.Shown to 7, Field.Lap to 9, Field.Laps to 9, Field.Board to 6, Field.Nearby to 7),
            arrayOf(Field.Event to 7, Field.Shown to 7, Field.Lap to 1, Field.Laps to 2, Field.Board to 3, Field.Chase to 1, Field.Police to 3),
            arrayOf(Field.Event to 18, Field.Shown to 4, Field.Gate to 10, Field.Gates to 32, Field.TimeLeft to 12340),
            arrayOf(Field.Event to 21, Field.Shown to 6, Field.Lap to 1, Field.Laps to 5, Field.Scene to 0, Field.GoldTime to 599990),
        ).map { event ->
            frame(
                Field.Speed to 288, Field.Dial to 200, Field.Miles to 1, Field.Gear to 6, Field.Revs to 9999, Field.RedLine to 8000, Field.DialEnd to 9000,
                Field.Condition to 0, Field.Magazine to 5, Field.Clip to 3, Field.Boost to 1000, Field.Rank to 6, Field.Cars to 6, Field.LapTime to 3599999,
                Field.LastLap to 3599999, Field.TimeLeft to -1, Field.Money to -1, Field.Scene to 1, Field.Event to 1, *event,
            ).also { v -> for (i in 0 until v[Field.Board]) v.put(28 + 6 * i, "Player 123456789").put(32 + 6 * i, Int.MIN_VALUE, i / 3 % 2) }
        },
    )

    override val repainting get() = setOf(PanelGame.MidnightClub3, PanelGame.MidnightClub3Later, PanelGame.MidnightClub3Remix, PanelGame.MidnightClub3RemixEurope)
}
