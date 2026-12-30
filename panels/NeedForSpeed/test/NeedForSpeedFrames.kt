// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Underground2, MostWanted, MostWantedBlack, Underground2Europe, MostWantedEurope, MostWantedEurope2 for the tests that go over all pages. */
internal object NeedForSpeedFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Underground2 to listOf(
            frame(
                Field.Speed to 240, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Money to 9999999,
                Field.Nitrous to -1, Field.Scene to 4000, Field.Nearby to 8,
            ).also { v -> for (i in 0 until 8) v.put(2 * i, 0, 0xffffff00.toInt() or i + 3) },
            frame(*nitrous, Field.Shown to 23, Field.Scene to 4000, Field.Board to 6).also { v ->
                for (i in 0 until 6) v.put(28 + 6 * i, "Kristian Westwood").put(32 + 6 * i, 123456, i and 1)
            },
            frame(*nitrous, Field.Shown to 5),
        ),
        PanelGame.MostWanted to listOf(
            frame(*nitrous, Field.Shown to 0, Field.Money to -1, Field.Scene to 4000, *chase),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 4000, Field.Board to 4, Field.Heat to 5900).also { v ->
                for (i in 0 until 4) v.put(28 + 6 * i, "VERSHININ").put(32 + 6 * i, 9999, i and 1)
            },
        ).onEach { v -> for (i in 0 until 4) v.put(52 + 3 * i, i, 99999, 240000) },
    )
}
