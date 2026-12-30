// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SlyCooper, SlyRaccoon for the tests that go over all pages. */
internal object ThiefFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SlyCooper to listOf(2 to 127, 2 to 0, 5 to 127, 6 to 0, 0 to 0).flatMap { (scene, moves) -> listOf(3, 9).map { Triple(scene, moves, it) } }
            .map { (scene, moves, levels) ->
                frame(
                    Field.Scene to scene, Field.Room to 2, Field.Lives to 99, Field.Charms to 2, Field.Money to 99, Field.Bottles to 40,
                    Field.BottlesCap to 40, Field.Progress to 100, Field.Powers to moves, Field.Selected to if (moves == 0) -1 else 5,
                ).also { v ->
                    for (i in 0 until 45) if (i % 9 < levels) v.put(i, 0x1ef or (5990 shl 16))
                    for (i in 0 until 5) v.put(45 + i, 3 or (9 shl 8) or (9 shl 16) or (9 shl 24))
                    // A level with things of its own to count has no clues.
                    if (scene == 5) {
                        v.values[Field.BottlesCap.ordinal] = 0
                        v.put(50, 'N'.code, 48, 50, 'T'.code, 5990, 0, 'z'.code, 80, 4)
                    }
                }
            },
    )

    override val repainting get() = setOf(PanelGame.SlyCooper, PanelGame.SlyRaccoon)
}
