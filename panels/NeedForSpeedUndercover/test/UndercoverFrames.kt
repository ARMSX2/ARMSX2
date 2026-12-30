// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Undercover for the tests that go over all pages. */
internal object UndercoverFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Undercover to listOf(
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Nearby to 7, Field.Money to -1, Field.Covered to -1),
            frame(*nitrous, Field.Shown to 5, Field.Scene to 1, Field.Gate to 10, Field.Gates to 12, Field.Money to 99999999),
            frame(*nitrous, Field.Shown to 5, Field.Scene to 1, Field.Covered to 100, *chase, Field.Money to 99999999),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Laps to 0, Field.Lap to 99, Field.Driven to 999999, Field.Money to -1),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1, Field.Heat to 10000, Field.Covered to -1, Field.Money to -1),
        ).onEach { v ->
            v.values[Field.Factor.ordinal] = 20
            v.values[Field.ExperienceCap.ordinal] = 1000
        },
    )

    override val repainting get() = setOf(PanelGame.Undercover)
}
