// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of AceCombat5 for the tests that go over all pages. */
internal object AceCombatFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.AceCombat5 to listOf(0, 1).map { arcade ->
            frame(
                Field.Speed to 2400, Field.Altitude to 65000, Field.TimeLeft to 599900, Field.Score to 99999, Field.Arcade to arcade, Field.Downed to 99,
                Field.Targets to 99, Field.Miles to 1, Field.Order to 7, Field.Clip to 999, Field.Reserve to 100, Field.Special to 100, Field.Capacity to 1000,
                Field.Selected to arcade, Field.Facing to 359, Field.Reach to 5000,
            ).put(0, "SP.WPN").put(2, -1, -32000 shl 16 or 32000, -32000 shl 16 or 32000)
        },
    )
}
