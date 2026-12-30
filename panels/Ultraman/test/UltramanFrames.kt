// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Ultraman for the tests that go over all pages. */
internal object UltramanFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Ultraman to frame(Field.Health to 1536, Field.FoeHealth to 1024, Field.TimeLeft to 180)
            .put(0, 1536, 1, 0, 0, 0, 0, 0, 0, 1024, 3, 127, 0, 0, 0, 0, 0, 4, 3),
    )
}
