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

    fun battle(): GamePanelFrame {
        val v = party(3)
        v.values[Field.InFight.ordinal] = 1
        v.put(15, 0x780021, 0x800014, 0x800000, 0x04040203, 0x0501, 0x320103, 0x203, 3)
        return v.put(55, "Special Attack").put(60, 0x10200)
    }

    fun target() = battle().put(22, 0x40403, (166 shl 16) or 602).put(24, "Soldier A")
        .put(50, "Healing Spell").put(60, 0x10204)

    override fun usual() = (1..Xenosaga3Frame.PARTY).map { size ->
        val v = party(size)
        if (size in listOf(1, 3, 6, 10))
            v.put(50, "Healing").put(55, "Special Attack").put(60, 0x204)
        PanelGame.Xenosaga3 to v
    } + listOf(PanelGame.Xenosaga3 to battle(), PanelGame.Xenosaga3 to target())
}
