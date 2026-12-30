// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of JustCause, JustCauseEurope for the tests that go over all pages. */
internal object JustCauseFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.JustCause to frame(
            Field.Altitude to 500, Field.Height to 205, Field.Reach to 99999, Field.Miles to 1,
            Field.Wanted to 5, Field.Heat to 3, Field.Points to 255,
        ),
        PanelGame.JustCauseEurope to frame(Field.Altitude to -1, Field.Reach to 1858, Field.Wanted to 2),
    )
}
