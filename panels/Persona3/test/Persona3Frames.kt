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
        if (count == 3) {
            v.put(16, 0x40107).put(47, "Support")
            repeat(3) { v.put(17 + it * 5, "Shadow") }
        } else if (count == 4) {
            v.put(16, 0x153f)
            repeat(6) { v.put(17 + it * 5, "WWWWWWWWWWWWWWWW$it") }
        }
        PanelGame.Persona3 to v
    }
}
