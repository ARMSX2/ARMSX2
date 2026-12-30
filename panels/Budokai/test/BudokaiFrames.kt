// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Budokai3 for the tests that go over all pages. */
internal object BudokaiFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Budokai3 to frame(
            Field.Health to 7000, Field.Capacity to 7000, Field.FoeHealth to 1887, Field.FoeCapacity to 3000,
        ).put(0, 0, 133, 7000, 3912, 5, 3),
    )
}
