// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Xenosaga for the tests that go over all pages. */
internal object XenosagaFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Xenosaga to listOf(1, 2, 3, 4, 6, -1, -2, -3).flatMap { size -> listOf(0, -1).map { size to it } }.map { (size, acts) ->
            // Below 0 it is a fight.
            val v = frame(Field.Members to kotlin.math.abs(size), Field.Money to 999999999, Field.Area to 803, Field.InFight to if (size < 0) 1 else 0, Field.Selected to acts)
            for (i in 0 until kotlin.math.abs(size)) v.put(i * 8, 0x80ff6303.toInt(), 9999 or (9999 shl 16), 999 or (999 shl 16), 9999999, 99999999, 9999 or (9999 shl 16), 9999 or (100 shl 16), 270 or (5 shl 16))
            if (size < 0) v.put(48, 0x0d0e0201, 0x0fff0307, 166 or (2 shl 16), -1, *IntArray(8) { 0x100000 or (it * 14) or (it * 16 shl 8) or (it % 2 shl 16) }, -1, -1, -1, 340 or (100 shl 16)) else v.put(48, *IntArray(12) { -1 })
        },
    )
}
