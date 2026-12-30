// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DarkAlliance, DarkAlliance2 for the tests that go over all pages. */
internal object DarkAllianceFrames : PanelFrames {
    /** The largest values in both parts of Dark Alliance. */
    private fun alliance(map: Int, arrows: Int) = frame(
        Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 9999, Field.MagicCap to 9999, Field.Level to 99, Field.Learning to map,
        Field.Experience to 0, Field.ExperienceCap to 9999999, Field.Money to 99999999, Field.Burden to 9999, Field.BurdenCap to 999,
        Field.HealthPotions to 999, Field.ManaPotions to 999, Field.Reserve to arrows, Field.Uncovered to map, Field.Quests to 64,
    )

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DarkAlliance to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            // All of the spells, or none.
            alliance(map, arrows).also { v -> if (map == 1) v.put(0, 0x04030201, 0x08070605, 0x0c0b0a09, 0x000f0e0d) }
        },
        PanelGame.DarkAlliance2 to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            alliance(map, arrows).put(0, 0x56040302)
        },
    )

    override val repainting get() = setOf(PanelGame.DarkAlliance, PanelGame.DarkAlliance2)
}
