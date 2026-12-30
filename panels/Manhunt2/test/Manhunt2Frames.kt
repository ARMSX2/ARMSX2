// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Manhunt2, Manhunt2Europe for the tests that go over all pages. */
internal object Manhunt2Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Manhunt2 to listOf(Manhunt2GaugesTest.ward(), Manhunt2GaugesTest.hunted()),
    )
}
