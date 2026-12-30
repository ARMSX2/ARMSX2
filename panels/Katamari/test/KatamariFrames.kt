// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Katamari for the tests that go over all pages. */
internal object KatamariFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Katamari to listOf(
            frame(Field.Diameter to 99999999, Field.StartDiameter to 100000, Field.GoalDiameter to 99900000),
            frame(Field.Diameter to 5000, Field.StartDiameter to 5000),
        ),
    )
}
