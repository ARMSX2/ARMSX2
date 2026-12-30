// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of FatalFrame for the tests that go over all pages. */
internal object FatalFrameFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.FatalFrame to frame(
            Field.Health to 500, Field.Capacity to 500, Field.Held to 3, Field.Clip to 99, Field.Score to 99999999,
        ).put(0, 99, 99, 99, 99, 99, 99, 99, 1, 3, 3, 3, 10000, 9999),
    )
}
