// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DownhillDomination, DownhillDominationEurope for the tests that go over all pages. */
internal object DownhillDominationFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DownhillDomination to listOf(1, 10).map { riders ->
            frame().also { v ->
                val values = intArrayOf(99, 3599, 999999, 1000, 1000, 4, 99, riders, riders) + IntArray(riders) { if (it == 0) 0 else 1000 }
                for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
            }
        },
    )
}
