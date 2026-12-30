// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ApeEscape2 for the tests that go over all pages. */
internal object ApeEscape2Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ApeEscape2 to listOf(ApeEscape2GaugesTest.park(), ApeEscape2GaugesTest.city(), ApeEscape2GaugesTest.trainer()),
    )
}
