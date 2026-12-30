// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ChampionsOfNorrath, ChampionsOfNorrathEurope, ChampionsOfNorrathSpain for the tests that go over all pages. */
internal object NorrathFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ChampionsOfNorrath to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            frame(
                Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 9999, Field.MagicCap to 9999, Field.Level to 100, Field.Learning to map,
                Field.Experience to 0, Field.ExperienceCap to 9999999, Field.Money to 99999999, Field.Burden to 9999, Field.BurdenCap to 999,
                Field.HealthPotions to 999, Field.ManaPotions to 999, Field.Reserve to arrows, Field.Uncovered to map, Field.Quests to 64,
            ).put(0, 0x01020304, 0x05060708, 0x0b020901)
        },
    )

    override val repainting get() = setOf(PanelGame.ChampionsOfNorrath, PanelGame.ChampionsOfNorrathEurope, PanelGame.ChampionsOfNorrathSpain)
}
