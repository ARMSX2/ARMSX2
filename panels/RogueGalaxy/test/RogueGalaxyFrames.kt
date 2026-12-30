// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of RogueGalaxy for the tests that go over all pages. */
internal object RogueGalaxyFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.RogueGalaxy to listOf(0, 1).map { fight ->
            frame(Field.Money to 99999999, Field.InFight to fight, Field.Selected to 1, Field.Scene to 5).also { v ->
                for (i in 0 until 3) v.put(i * 9, i + 1, 99, if (i == 2) 0 else 9999, 9999, 999, 999, 999999, 999999, 1000)
            }
        },
    )

    override val repainting get() = setOf(PanelGame.RogueGalaxy)
}
