// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object NocturneFrames : PanelFrames {
    override fun usual() = (1..4).map { count ->
        val icons = if (count == 1) 0x101 else 0x244
        val v = frame(Field.Members to count, Field.Selected to count - 1, Field.TurnIcons to icons)
        repeat(count) { i ->
            v.put(i * 5, (999 shl 16) or 999, (999 shl 16) or 999)
            if (i != 0) v.put(i * 5 + 2, "Amber Spirit")
        }
        if (count == 1) v.put(61, 1 shl 16, 0x04030407, 3).put(35, 6)
        if (count == 4) {
            v.put(35, 3)
            repeat(32) { i -> v.put(GamePanelFrame.POINT_COUNT + 32 + 4 * i, "Ice Breath") }
        }
        PanelGame.Nocturne to v
    }
}
