// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SonicUnleashed, SonicUnleashedEurope for the tests that go over all pages. */
internal object SonicUnleashedFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SonicUnleashed to listOf(SonicUnleashedGaugesTest.day(), SonicUnleashedGaugesTest.night(), SonicUnleashedGaugesTest.temple()),
    )
}
