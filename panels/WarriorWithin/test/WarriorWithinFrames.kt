// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of WarriorWithin, WarriorWithinEurope for the tests that go over all pages. */
internal object WarriorWithinFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.WarriorWithin to frame(
            Field.Health to 375, Field.Capacity to 375, Field.Magic to 6, Field.MagicCap to 6, Field.TimeLeft to 1000,
        ),
        PanelGame.WarriorWithinEurope to frame(
            Field.Health to 0, Field.Capacity to 175, Field.Magic to 0, Field.MagicCap to 4, Field.TimeLeft to 812, Field.Shown to 1,
        ),
    )
}
