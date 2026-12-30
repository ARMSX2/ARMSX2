// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SamuraiChamploo for the tests that go over all pages. */
internal object SamuraiChamplooFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SamuraiChamploo to listOf(SamuraiChamplooGaugesTest.frame()),
    )
}
