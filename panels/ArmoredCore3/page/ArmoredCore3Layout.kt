// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** Where an armored core carries a weapon: GamePanels::Mount, in its order, named as in the game's cockpit. */
internal enum class Mount(val label: String) {
    RightArm("ARM UNIT R"), LeftBack("BACK UNIT L"), RightBack("BACK UNIT R"), Inside("INSIDE"), BothBacks("BACK UNIT"),
    LeftArm("ARM UNIT L"), BothArms("ARM UNIT"),
}

/** One of the [Field.Weapons] of Armored Core 3, which its reader keeps in place of the positions. */
internal class Weapon(v: GamePanelFrame, index: Int) {
    val left = ArmoredCore3Frame(v).left(index)

    /** 0 for a weapon that needs no rounds. */
    val most = ArmoredCore3Frame(v).most(index)
    val mount = Mount.entries[ArmoredCore3Frame(v).mount(index)]
    val kind = ArmoredCore3Frame(v).kind(index).trimEnd()
    val inHand = ArmoredCore3Frame(v).selected == index

    companion object {
        const val SIZE = ArmoredCore3Frame.WEAPON_SIZE
    }
}

/** What a mark on the radar of Armored Core 3 stands for: GamePanels::RadarMark, in its order. */
internal enum class RadarMark { Foe, Missile, Friend }

/**
 * The radar of Armored Core 3, which its reader keeps after the weapons. Places are in thousandths of the radar's range from
 * the player.
 */
internal class RadarReading(v: GamePanelFrame) {
    private val panel = ArmoredCore3Frame(v)
    private val at = panel.weapons * Weapon.SIZE

    /** The sides of the two borders around the mission's area, the inner one first: two to the east of him and two to the north. */
    val borders = List(2) { i ->
        val side = at + 2 * i
        intArrayOf(panel.borderFirst(side), panel.borderSecond(side), panel.borderFirst(side + 1), panel.borderSecond(side + 1))
    }

    /** Ahead of the player is up, as on the game's own radar. */
    inner class Mark(index: Int) {
        val right = panel.right(at + index)
        val ahead = panel.ahead(at + index)
        val kind = RadarMark.entries[panel.markKind(at + index)]

        /** From -1, far above the player, to 1, far below. */
        val lower = panel.lower(at + index).toFloat() / LOWEST
    }

    val marks = List(panel.nearby) { Mark(it) }

    companion object {
        const val LOWEST = 127
    }
}
