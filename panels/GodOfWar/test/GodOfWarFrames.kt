// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of GodOfWar2, GodOfWar2Europe for the tests that go over all pages. */
internal object GodOfWarFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.GodOfWar2 to frame(*kratos),
        PanelGame.GodOfWar2 to frame(Field.Magic to -1, Field.Rage to -1),
    )
}
