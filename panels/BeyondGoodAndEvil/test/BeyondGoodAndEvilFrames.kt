// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of BeyondGoodAndEvil for the tests that go over all pages. */
internal object BeyondGoodAndEvilFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.BeyondGoodAndEvil to listOf(true, false).map { much ->
            frame(
                Field.Health to if (much) 39 else 4, Field.Capacity to if (much) 40 else 4, Field.Money to 999999, Field.Held to 30, Field.BagRows to if (much) 40 else 4,
                Field.East to 320, Field.North to 880, Field.Storey to 4, Field.Mapped to if (much) 7 else 0, Field.Words to 9,
            ).put(0, 8, if (much) 1 else -1, 8, 8, 88, 5, 56).put(7, *IntArray(40) { if (much || it < 4) 0x28 or (if (it == 2) 0x200 else 0) or (9999 shl 16) else 0 })
        },
    )

    override val repainting get() = setOf(PanelGame.BeyondGoodAndEvil)
}
