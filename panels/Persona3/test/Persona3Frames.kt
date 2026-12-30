// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object Persona3Frames : PanelFrames {
    override fun usual() = (1..4).map { count ->
        val v = frame(Field.Members to count, Field.Selected to count - 1)
        repeat(count) { i ->
            v.put(i * 4, 999 shl 16 or 999, 999 shl 16 or 999)
            if (i != 0) v.put(i * 4 + 2, "WWWWWWWW")
        }
        PanelGame.Persona3 to v
    }
}
