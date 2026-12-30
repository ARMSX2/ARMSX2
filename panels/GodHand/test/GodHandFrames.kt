// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of GodHand, GodHandEurope for the tests that go over all pages. */
internal object GodHandFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.GodHand to listOf(
            frame(
                Field.Health to 2000, Field.Capacity to 2000, Field.Tension to 1000, Field.TensionCap to 1000, Field.TensionNeeded to 500, Field.Level to 4,
                Field.Progress to 999, Field.Money to 9999999, Field.Orbs to 6, Field.OrbsCap to 6,
            ),
        ),
    )
}
