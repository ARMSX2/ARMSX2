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

    fun battle() = party(4, 1).also { v ->
        val points = Field.Points.ordinal
        val crowd = points + GamePanelFrame.POINT_COUNT
        v.values[points + 20] = 3
        v.values[points + 43] = 0x60a36001
        v.values[points + 49] = 0x96
        v.values[crowd + 32] = 0x656f46
        v.values[crowd + 44] = 0x746948
        v.values[crowd + 52] = 0x796c6c41
        v.values[crowd + 64] = 0x65727543
        v.values[crowd + 272] = 0x6f47
    }

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf(
        PanelGame.FinalFantasyXII to listOf(party(1, 0), party(2, 1), party(3, 0), party(4, 2), battle()),
    )
}
