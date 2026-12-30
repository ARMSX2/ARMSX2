// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of LegoBatman for the tests that go over all pages. */
internal object LegoBatmanFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.LegoBatman to listOf(
            frame(Field.Members to 2).also { v ->
                for ((i, value) in listOf(1, 0, 1, 0, 12, 12, 999999999, 1, 1, 1, 1, 1, 12, 12, 999999999, 3, 3840).withIndex()) v.values[Field.Points.ordinal + i] = value
            },
        ),
    )
}
