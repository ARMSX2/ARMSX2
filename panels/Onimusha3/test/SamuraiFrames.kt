// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Onimusha3 for the tests that go over all pages. */
internal object SamuraiFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Onimusha3 to listOf(0, 1, 2, 3).flatMap { hero -> listOf(true, false).map { hero to it } }.map { (hero, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 9999999, Field.Level to 99,
                Field.Experience to 999, Field.ExperienceCap to 1000, Field.Orbs to 5, Field.OrbsCap to 5, Field.Special to intArrayOf(5, 0, 6, 0)[hero],
                Field.Clip to if (much) 99 else -1, Field.Held to intArrayOf(1, 0x11, 0x20, 0x28)[hero], Field.Scene to ((if (much) 1 else 16) or (hero shl 8)),
                Field.TimeLeft to if (much) 599900 else -1,
            ).put(1, *IntArray(21) { if (much) 0xfff5 else 0 }).put(22, *IntArray(6) { if (much) 99 else 0 }).put(28, *IntArray(36) { if (much) 0x160 + it shl 16 or 99 else 0 })
        },
    )
}
