// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Bully for the tests that go over all pages. */
internal object BullyFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Bully to frame(
            Field.Hour to 23, Field.Minute to 58, Field.Health to 240, Field.Capacity to 200, Field.Heat to 1000, Field.Money to 123456789,
        ),
    )
}
