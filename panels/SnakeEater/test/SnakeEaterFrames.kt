// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SnakeEater, SnakeEaterOriginal, SnakeEaterEurope for the tests that go over all pages. */
internal object SnakeEaterFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SnakeEater to listOf(
            frame(
                Field.Health to 255, Field.Capacity to 255, Field.Stamina to 30000, Field.StaminaCap to 30000, Field.Camo to 100, Field.Uniform to 1,
                Field.Face to 1,
            ),
            frame(Field.Camo to -100, Field.Uniform to -1, Field.Face to -1),
        ),
    )
}
