// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of UltimateSpiderMan for the tests that go over all pages. */
internal object UltimateSpiderManFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.UltimateSpiderMan to listOf(
            frame(Field.Health to 1000, Field.Capacity to 1000, Field.Face to 2),
            frame(Field.Health to 1000, Field.Capacity to 1000, Field.Face to 2, Field.Foe to 3, Field.FoeHealth to 1000, Field.FoeCapacity to 1000),
        ),
    )
}
