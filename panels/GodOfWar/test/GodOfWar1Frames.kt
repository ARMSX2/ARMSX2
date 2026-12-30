// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of GodOfWar, GodOfWarEurope for the tests that go over all pages. */
internal object GodOfWar1Frames : PanelFrames {
    private val relics = arrayOf(*kratos, Field.Weapons to 6, Field.Keys to 1, Field.Trident to 1, Field.Spell to 1)

    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.GodOfWar to frame(*relics).also { v ->
            for (i in 0 until 6) for ((j, value) in listOf(4, 11250, 12000).withIndex()) v.values[Field.Points.ordinal + 3 * i + j] = value
        },
        PanelGame.GodOfWar to frame(*kratos),
    )
}
