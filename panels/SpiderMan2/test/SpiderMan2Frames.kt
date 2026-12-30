// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SpiderMan2, SpiderMan2Europe for the tests that go over all pages. */
internal object SpiderMan2Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SpiderMan2 to listOf(frame(Field.Health to 1000, Field.Capacity to 1000, Field.Charging to 1000, Field.SlowMotion to 1000)),
    )
}
