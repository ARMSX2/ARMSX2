// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of RatchetClank3 for the tests that go over all pages. */
internal object RatchetFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.RatchetClank3 to listOf(0, 2, 7, 20).map { count ->
            frame(
                Field.Health to 100, Field.Capacity to 100, Field.Money to 9999999, Field.Experience to 99999, Field.ExperienceCap to 99999,
                Field.Weapons to count, Field.Selected to 0, Field.Unexplored to count - 2,
            ).also { v -> for (i in 0 until count) v.put(i * 2, 200 shl 16 or 200, i + 10 shl 16 or (5 shl 8) or 50) }
        },
    )

    override val repainting get() = setOf(PanelGame.RatchetClank3)
}
