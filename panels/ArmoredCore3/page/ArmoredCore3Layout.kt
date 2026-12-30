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
    private val at = Field.Points.ordinal + index * SIZE
    val left = v.values[at] ushr 16

    /** 0 for a weapon that needs no rounds. */
    val most = v.values[at] and 0xffff
    val mount = Mount.entries[v.values[at + 1]]
    val kind = String(CharArray(16) { (v.values[at + 2 + it / 4] ushr it % 4 * 8 and 0xff).toChar() }).trimEnd()
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 6
    }
}

/** What a mark on the radar of Armored Core 3 stands for: GamePanels::RadarMark, in its order. */
internal enum class RadarMark { Foe, Missile, Friend }

/**
 * The radar of Armored Core 3, which its reader keeps after the weapons. Places are in thousandths of the radar's range from
 * the player.
 */
internal class RadarReading(private val v: GamePanelFrame) {
    private val at = v[Field.Weapons] * Weapon.SIZE

    /** The sides of the two borders around the mission's area, the inner one first: two to the east of him and two to the north. */
    val borders = List(2) { i -> with(v) { intArrayOf(pointX(at + 2 * i), pointY(at + 2 * i), pointX(at + 2 * i + 1), pointY(at + 2 * i + 1)) } }

    /** Ahead of the player is up, as on the game's own radar. */
    inner class Mark(index: Int) {
        private val bits = v.values[Field.Points.ordinal + at + BORDERS + index]
        val right = bits shr 21
        val ahead = bits shl 11 shr 21
        val kind = RadarMark.entries[bits ushr 8 and 3]

        /** From -1, far above the player, to 1, far below. */
        val lower = bits.toByte().toFloat() / LOWEST
    }

    val marks = List(v[Field.Nearby]) { Mark(it) }

    companion object {
        const val BORDERS = 4
        const val LOWEST = 127
    }
}
