// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SpiderMan3 for the tests that go over all pages. */
internal object SpiderManFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SpiderMan3 to listOf("Defeat the H-Bombers", "Find incriminating evidence and take it to the police station", "").flatMap { goal ->
            listOf(0, 1).map { indoors ->
                frame(
                    Field.Health to 1000, Field.Capacity to 1000, Field.Adrenaline to 1000, Field.HeroPoints to 99999, Field.Progress to 999,
                    Field.Indoors to indoors,
                ).put(45, goal)
            }
        },
    )
}
