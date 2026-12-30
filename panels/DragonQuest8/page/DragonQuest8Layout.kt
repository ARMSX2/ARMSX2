// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What can be wrong with a character of Dragon Quest VIII: GamePanels::Ailment, in its order, and the game's words for it. */
internal enum class Ailment { Paralysed, Asleep, Confused, Envenomated, Poisoned, Dazzled, Fizzled, Cursed }

/** One of the [Field.Members] of the party in Dragon Quest VIII, which its reader keeps in place of the positions. */
internal class Member(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE
    private val more = v.values[at + 6]
    val name = v.text(index * SIZE, 3)
    val health = v.pointX(index * SIZE + 3)
    val mostHealth = v.pointY(index * SIZE + 3)
    val magic = v.pointX(index * SIZE + 4)
    val mostMagic = v.pointY(index * SIZE + 4)

    /** The experience that is missing for the next level, or 0 at the last. */
    val toNext = v.values[at + 5]
    val level = more and 0xff

    /** What tension adds, as the game says it: 0, 5, 20, 50 or 100. */
    val tension = TENSION[more ushr 8 and 0xff]
    val ailments = Ailment.entries.filter { more ushr 16 + it.ordinal and 1 != 0 }

    companion object {
        const val SIZE = 7
        val TENSION = intArrayOf(0, 5, 20, 50, 100)
    }
}

/** One of the kinds of [Field.Foes] in a fight of Dragon Quest VIII, after the characters. */
internal class FoeKind(v: GamePanelFrame, index: Int) {
    val name = v.text(AT + index * SIZE, 6)
    val count = v.values[Field.Points.ordinal + AT + index * SIZE + 6]

    companion object {
        const val AT = 28
        const val SIZE = 7

        /** The name of the place is there instead while there is no fight. It takes this many values. */
        const val PLACE_SIZE = 13
    }
}
