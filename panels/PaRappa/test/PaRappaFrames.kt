// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of PaRappa2, PaRappa2Europe for the tests that go over all pages. */
internal object PaRappaFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.PaRappa2 to frame(Field.Members to 1, Field.Rank to 72, Field.Score to 99999),
        PanelGame.PaRappa2Europe to frame(Field.Members to 2, Field.Score to 9999, Field.Shown to 3).put(0, -9999, 833, 633),
    )
}
