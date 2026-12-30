// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ModernCombat, ModernCombatEurope for the tests that go over all pages. */
internal object CombatFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ModernCombat to listOf(0, 1).flatMap { car -> listOf(5, 2, 0).map { car to it } }.map { (car, weapons) ->
            frame(
                Field.Health to 1000, Field.Capacity to 1000, Field.Vehicle to car, Field.Condition to 1000, Field.Seats to 0xaaaa, Field.Held to if (weapons > 2) -1 else 8,
                Field.Clip to 9999, Field.Reserve to -1, Field.Weapons to weapons, Field.Kit to 5, Field.Pose to 2, Field.Played to 35999, Field.Score to 9999999,
                Field.Factor to 9, Field.Boost to 5000, Field.Effort to 0x6467, Field.TimeLeft to if (car == 0) 599999 else 0, Field.Radar to 180, Field.East to 2000,
                Field.North to 2000, Field.Facing to 359, Field.Nearby to 29,
            ).put(0, *IntArray(weapons) { 63 or (999 shl 6) or (999 shl 16) }).put(5, *IntArray(58) { if (it % 2 == 0) 2000 + it * 5 shl 16 or 2000 else 0xf00f80 or it % 5 + 1 })
        },
    )

    override val repainting get() = setOf(PanelGame.ModernCombat, PanelGame.ModernCombatEurope)
}
