// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Burnout3, Burnout3Europe for the tests that go over all pages. */
internal object BurnoutFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Burnout3 to listOf(
            frame(Field.Speed to 330),
            frame(Field.Speed to 330, Field.Nearby to 1, Field.Boost to 125, Field.Factor to 1).put(0, 1500 shl 16),
            frame(Field.Speed to 8700, Field.Boost to 1000, Field.Factor to 4).put(5, 29, 40, 19),
        ),
    )
}
