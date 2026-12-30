// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object MSSagaFrames : PanelFrames {
    override fun usual() = (1..MSSagaFrame.PARTY).map { count ->
        val v = frame(Field.Members to count, Field.Money to 99999999).put(60, 0x63636363, 0x6363, 0x09090909, 0x0909)
        repeat(count) { i ->
            v.put(i * 10, 9999 shl 16 or 9999, 999 shl 16 or 999)
                .put(i * 10 + 2, "Twelve Pilot").put(i * 10 + 5, "Test Mobile Suit X")
        }
        PanelGame.MSSaga to v
    }
}
