// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of MagnaCarta for the tests that go over all pages. */
internal object MagnaFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.MagnaCarta to listOf(0, 1).flatMap { fights ->
            listOf(1, 3, 11).map { count ->
                val members = IntArray(2 * count) { if (it % 2 == 0) (it / 2 % 13 or (99 shl 8) or (100 shl 16) or (if (it < 6) 1 shl 24 else 0)) else (9999 shl 16 or 9999) }
                frame(
                    Field.InFight to fights, Field.Money to 9999999, Field.Members to count, Field.Scene to if (fights == 0 && count > 1) 4721 else 0, Field.MagnaChi to 0x77777777,
                    Field.MagnaLead to 1000, Field.MagnaFoeLead to 1000, Field.MagnaLeadCost to 30, Field.MagnaFoeLeadCost to 500, Field.Nearby to 18,
                ).put(0, *members).put(22, if (fights == 0) "The Great Temple of the " else "").also { v ->
                    if (fights == 1) for (i in 0..2) v.put(28 + 11 * i, 5 or (0x1f shl 4)).put(29 + 11 * i, "Spell of Revival WWW").put(34 + 11 * i, "Ryusei Ikko Kai WWWW")
                }
            }
        },
    )
}
