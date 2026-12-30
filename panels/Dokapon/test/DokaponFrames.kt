// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Dokapon for the tests that go over all pages. */
internal object DokaponFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Dokapon to frame(
            Field.Health to 9999, Field.Capacity to 9999, Field.Day to 6, Field.Members to 4, Field.Level to 99,
            Field.Rank to 4, Field.Money to -999999999,
        ).put(0, 999, 999, 999, 999, 999).put(11, "Alexander").put(25, "Supernova").put(39, "Explorer").put(53, "Navigator")
            .put(23, 99).put(37, 99).put(51, 99),
    )
}
