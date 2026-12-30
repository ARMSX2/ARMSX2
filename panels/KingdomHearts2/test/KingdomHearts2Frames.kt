// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of KingdomHearts2 for the tests that go over all pages. */
internal object KingdomHearts2Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.KingdomHearts2 to listOf(0 to 0, 1 to 0, 0 to 2, 1 to 2, 0 to 1).map { (map, friends) ->
            frame(
                Field.Health to 100, Field.Capacity to 120, Field.Magic to 100, Field.MagicCap to 100, Field.Shown to 3, Field.Changed to 1,
                Field.Energy to 500, Field.Level to 9, Field.Condition to 1, Field.Scene to (18 shl 8), Field.Radar to map, Field.Members to friends,
            ).also { v -> for (i in 0 until friends) v.put(i * 3, 30 shl 16 or 40, 50 shl 16 or 100, i) }
        },
    )

    override val repainting get() = setOf(PanelGame.KingdomHearts2)
}
