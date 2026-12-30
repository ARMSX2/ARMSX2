// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ReturnOfTheKing for the tests that go over all pages. */
internal object ReturnOfTheKingFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ReturnOfTheKing to listOf(
            frame().put(0, 1, 1, 571, 1000, 111, 30, 3775, 10000),
            frame().put(0, 0, 0, 1000, 0, 0, 0, -1, -1),
        ),
    )
}
