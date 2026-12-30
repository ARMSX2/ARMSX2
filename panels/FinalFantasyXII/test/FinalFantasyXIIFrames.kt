// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object FinalFantasyXIIFrames : PanelFrames {
    fun party(size: Int, leader: Int) = frame(
        Field.Members to size, Field.Leading to leader, Field.Scene to if (size == 4) 13 else 0,
    ).also { v ->
        for (i in 0 until size) {
            val offset = Field.Points.ordinal + i * 4
            v.values[offset] = intArrayOf(3, 5, 0, 12)[i] or (if (i == 3) 256 else 0) or (if (i == 2) 0 else 512)
            v.values[offset + 1] = intArrayOf(99999, 1500, 0, 800)[i]
            v.values[offset + 2] = intArrayOf(99999, 3000, 999, 900)[i]
            v.values[offset + 3] = intArrayOf(9999, 41, 0, 178)[i] or (intArrayOf(1000, 440, -1, 340)[i] shl 16)
        }
    }

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf(
        PanelGame.FinalFantasyXII to listOf(party(1, 0), party(2, 1), party(3, 0), party(4, 2)),
    )
}
