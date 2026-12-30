// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ResidentEvil4, ResidentEvil4Europe for the tests that go over all pages. */
internal object ResidentEvilFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.ResidentEvil4 to frame(*leon),
        PanelGame.ResidentEvil4 to frame(Field.Room to -1, Field.Selected to -1, Field.CaseColumns to 10, Field.CaseRows to 6),
    )
}
