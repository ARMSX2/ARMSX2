// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ArmoredCore3 for the tests that go over all pages. */
internal object ArmoredCoreFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ArmoredCore3 to listOf(0, 1, 2, 3, 4, 5).map { count ->
            frame(
                Field.Health to 9999, Field.Heat to 1999, Field.Energy to 100, Field.Weapons to count, Field.Selected to 0,
            ).also { v ->
                for (i in 0 until count) {
                    v.put(6 * i, if (i == 2) 0 else 999 shl 16 or 999, i).put(6 * i + 2, if (i == 2) "LASER BLADE" else "DECOY DISPENSER")
                }
            }
        },
    )
}
