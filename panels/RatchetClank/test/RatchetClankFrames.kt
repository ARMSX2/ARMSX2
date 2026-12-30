// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of RatchetClank for the tests that go over all pages. */
internal object RatchetClankFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.RatchetClank to listOf(0, 1, 5, 15).map { count ->
            frame(
                Field.Health to 5, Field.Capacity to if (count > 1) 8 else 4, Field.Money to 9999999, Field.Weapons to count, Field.Selected to 0,
                Field.Held to if (count > 0) 10 else 0, Field.Scene to 16,
            ).also { v -> for (i in 0 until count) v.put(i * 2, 200 shl 16 or 200, i + 10 shl 16) }
        },
    )

    override val repainting get() = setOf(PanelGame.RatchetClank)
}
