// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of UltimateAlliance for the tests that go over all pages. */
internal object AllianceFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.UltimateAlliance to listOf(0, 1, 8).map { goals ->
            frame(Field.Selected to 3, Field.Members to 4, Field.Money to 99999999, Field.Goals to goals, Field.Nearby to 24).also { v ->
                for (i in 0 until 4) if (goals > 0 || i != 1)
                    v.put(7 * i, 98 or (99 shl 8), (9999 shl 16) or 9999, (9999 shl 16) or 9999, 697965, 999, 100 or (100 shl 8) or (goals shl 16), 0xffffff)
                v.put(28, (199 shl 8) or 3, (199 shl 8) or 1, 3, 3)
                for (i in 0 until goals) v.put(32 + i, 63 or (63 shl 8) or 0x10000)
            }
        },
    )

    override val repainting get() = setOf(PanelGame.UltimateAlliance)
}
