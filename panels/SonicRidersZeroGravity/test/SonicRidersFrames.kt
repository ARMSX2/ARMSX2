// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SonicRiders for the tests that go over all pages. */
internal object SonicRidersFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SonicRiders to listOf(SonicRidersGaugesTest.race(), SonicRidersGaugesTest.lesson()),
    )
}
