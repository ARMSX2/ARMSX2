// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Godfather, GodfatherEurope for the tests that go over all pages. */
internal object GodfatherFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Godfather to listOf(true, false).map { much ->
            frame(
                Field.Shown to if (much) 3 else 2, Field.Health to 4000, Field.Capacity to 4000, Field.Healing to 4000, Field.Money to 99999999, Field.Rank to 6,
                Field.Level to 50, Field.Progress to 1000, Field.East to 16384, Field.North to 11520, Field.Room to if (much) 6 else -1, Field.Heat to 5,
                Field.Chase to if (much) 1000 else -1, Field.Held to 26, Field.Clip to 75, Field.Reserve to 999, Field.Selected to if (much) 3 else -1,
            ).put(0, *IntArray(5) { 4 or (1 shl 8) }).put(5, *IntArray(11) { if (much) (it + 1) or (999 shl 8) or (3 shl 24) else 0 })
        },
    )

    override val repainting get() = setOf(PanelGame.Godfather, PanelGame.GodfatherEurope)
}
