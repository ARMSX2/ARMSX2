// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What a mark on the radar of Ace Combat 5 stands for: GamePanels::SkyMark, in its order. */
internal enum class SkyMark { Foe, HurtFoe, BrokenFoe, Friend, Wingman, Frame, Missile, Beyond }

/** What the wingmen of Ace Combat 5 have been told, in the game's words: GamePanels::WingOrder, in its order. */
internal enum class WingOrder(val label: String) { None(""), Attack("ATTACK"), Cover("COVER"), Disperse("DISPERSE") }

/**
 * What the reader of Ace Combat 5 keeps in place of the positions. Places are in tenths of a pixel of the game's own radar, or
 * of the map it shows instead while the player holds a button, from the middle of either.
 */
internal class SkyReading(private val v: GamePanelFrame) {
    val weapon = v.text(0, 2)

    /** How far each pylon of the chosen weapon is loaded, in percent. */
    val pylons = List(4) { v.values[Field.Points.ordinal + PYLONS] ushr it * 8 and 0xff }.filter { it != NO_PYLON }

    /** The sides of the mission's area: two to the right of the middle and two above it. On the radar these are east and north. */
    val border = with(v) { intArrayOf(pointX(BORDER), pointY(BORDER), pointX(BORDER + 1), pointY(BORDER + 1)) }
    val order = WingOrder.entries[v[Field.Order] and 3]
    val specialWeapons = v[Field.Order] and SPECIAL_WEAPONS != 0

    inner class Mark(index: Int) {
        private val bits = v.values[Field.Points.ordinal + MARKS + index]
        val right = bits shr 21
        val up = bits shl 11 shr 21
        private val sort = SkyMark.entries[bits ushr 7 and 7]
        val beyond = sort == SkyMark.Beyond
        val frame = sort == SkyMark.Frame

        /** Of a frame this is what is in it, and of one that is beyond the radar what waits there. */
        val kind = if (beyond || frame) SkyMark.entries[bits ushr 3 and 7] else sort

        /** Clockwise from up, in degrees. */
        val turn = (bits ushr 3 and 15) * 22.5f
        val onGround = bits and 4 != 0
        val chosen = bits and 2 != 0
        val goal = bits and 1 != 0
    }

    val marks = List(v[Field.Nearby]) { Mark(it) }

    /** What a radar of the foes sees, in whole pixels of the game. On the radar it is [SQUEEZED]. */
    inner class Ring(index: Int) {
        private val bits = v.values[Field.Points.ordinal + MARKS + v[Field.Nearby] + index]
        val right = bits shr 21
        val up = bits shl 11 shr 21
        val radius = bits and 0x3ff
    }

    val rings = List(v[Field.Rings]) { Ring(it) }

    companion object {
        const val PYLONS = 2
        const val NO_PYLON = 0xff
        const val BORDER = 3
        const val MARKS = 5

        /** How much narrower the game's radar draws its rings than high. */
        const val SQUEEZED = 52f / 64
        const val SPECIAL_WEAPONS = 4

        /** The radar's sides, how far it shows ahead and behind, and half a side of the map. */
        const val SIDE = 520
        const val AHEAD = 800
        const val BEHIND = 480
        const val MAP = 870

        /** What [Field.Reach] is long. */
        const val REACH = 760
    }
}
