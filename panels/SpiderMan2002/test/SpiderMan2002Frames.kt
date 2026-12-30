// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SpiderMan2002 for the tests that go over all pages. */
internal object SpiderMan2002Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SpiderMan2002 to listOf(SpiderMan2002GaugesTest.start(), SpiderMan2002GaugesTest.goblin(), SpiderMan2002GaugesTest.bombs(),
            SpiderMan2002GaugesTest.bombs(SpiderMan2002Offsets.KEYS to 0xff, SpiderMan2002Offsets.COUNT to 999)),
    )
}
