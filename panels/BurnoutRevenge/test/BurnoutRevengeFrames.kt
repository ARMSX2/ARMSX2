// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of BurnoutRevenge, BurnoutRevengeEurope for the tests that go over all pages. */
internal object BurnoutRevengeFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.BurnoutRevenge to frame(
            Field.Speed to 899, Field.LapTime to 5999990, Field.Medal to 2, Field.AimCount to 5999990, Field.Boost to 1000, Field.Factor to 4,
        ),
        PanelGame.BurnoutRevengeEurope to frame(Field.Speed to 0, Field.Miles to 1, Field.AimCount to 152000, Field.Factor to 4),
    )
}
