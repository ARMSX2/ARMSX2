// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Carbon, CarbonCollectors, CarbonEurope, CarbonEuropeCollectors, CarbonRussian for the tests that go over all pages. */
internal object CarbonFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Carbon to listOf(
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Nearby to 7, Field.Board to 6, Field.Crew to 1000, Field.Wingman to 1),
            frame(*nitrous, Field.Shown to 69, Field.Scene to 1, Field.Board to 4, Field.Gate to 10, Field.Gates to 12),
            frame(*nitrous, Field.Shown to 33, Field.Scene to 12, Field.Board to 4, Field.Score to 99999999, Field.Covered to 100),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Board to 6, *chase, Field.Money to -1),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1, Field.Money to 999999999, Field.Heat to 10000, Field.Covered to -1),
        ).onEach { v ->
            val beside = if (v[Field.Shown] > 7) 99999 else 59999
            for (i in 0 until v[Field.Board]) v.put(28 + 6 * i, "Player 123").put(32 + 6 * i, if (i == 3 || v[Field.Shown] > 7) beside else -beside, i % 3)
        },
    )

    override val repainting get() = setOf(PanelGame.Carbon, PanelGame.CarbonCollectors, PanelGame.CarbonEurope, PanelGame.CarbonEuropeCollectors, PanelGame.CarbonRussian)
}
