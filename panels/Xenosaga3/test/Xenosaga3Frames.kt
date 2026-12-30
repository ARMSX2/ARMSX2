// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object Xenosaga3Frames : PanelFrames {
    fun party(size: Int): GamePanelFrame {
        val data = frame(Field.Members to size, Field.Selected to minOf(2, size - 1))
        for (i in 0 until size) {
            val hp = when (i) {
                1 -> 0
                2 -> 124
                else -> 9999
            }
            data.put(5 * i, hp or (9999 shl 16), 999 or (999 shl 16), 99 or (1000 shl 8) or ((i + 1) shl 18))
            data.put(5 * i + 3, if (i == 0) "Alexiane" else "Member " + ('A' + i))
        }
        return data
    }

    override fun usual() = (1..Xenosaga3Frame.PARTY).map { PanelGame.Xenosaga3 to party(it) }
}
