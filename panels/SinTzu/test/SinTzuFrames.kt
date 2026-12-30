// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SinTzu for the tests that go over all pages. */
internal object SinTzuFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SinTzu to listOf(
            frame(Field.Members to 2).put(0, 2, 999, 999, 1, 999, 999, 5999, 1, 0, 1000, 100, 99, 0, 1, 1, 1000, 100, 99, 6),
            frame(Field.Members to 1).put(0, 2, 999, 999, -1, -1, -1, 5999, 1, 0, 1000, 100, 99, 0),
        ),
    )
}
