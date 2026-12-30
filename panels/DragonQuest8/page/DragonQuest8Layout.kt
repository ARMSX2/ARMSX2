// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What can be wrong with a character of Dragon Quest VIII: GamePanels::Ailment, in its order, and the game's words for it. */
internal enum class Ailment { Paralysed, Asleep, Confused, Envenomated, Poisoned, Dazzled, Fizzled, Cursed }

/** One of the [Field.Members] of the party in Dragon Quest VIII, which its reader keeps in place of the positions. */
internal class Member(v: GamePanelFrame, index: Int) {
    private val panel = DragonQuest8Frame(v)
    val name = panel.name(index)
    val health = panel.health(index)
    val mostHealth = panel.mostHealth(index)
    val magic = panel.magic(index)
    val mostMagic = panel.mostMagic(index)

    /** The experience that is missing for the next level, or 0 at the last. */
    val toNext = panel.toNext(index)
    val level = panel.level(index)

    /** What tension adds, as the game says it: 0, 5, 20, 50 or 100. */
    val tension = TENSION[panel.tension(index)]
    val ailments = Ailment.entries.filter { panel.ailments(index) ushr it.ordinal and 1 != 0 }

    companion object {
        const val SIZE = 7
        val TENSION = intArrayOf(0, 5, 20, 50, 100)
    }
}

/** One of the kinds of [Field.Foes] in a fight of Dragon Quest VIII, after the characters. */
internal class FoeKind(v: GamePanelFrame, index: Int) {
    val name = DragonQuest8Frame(v).foeName(index)
    val count = DragonQuest8Frame(v).foeCount(index)

    companion object {
        const val AT = 28
        const val SIZE = 7

        /** The name of the place is there instead while there is no fight. It takes this many values. */
        const val PLACE_SIZE = 13
    }
}
