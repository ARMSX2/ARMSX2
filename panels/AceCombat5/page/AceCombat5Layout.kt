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
internal class SkyReading(v: GamePanelFrame) {
    private val panel = AceCombat5Frame(v)
    val weapon = panel.weapon

    /** How far each pylon of the chosen weapon is loaded, in percent. */
    val pylons = List(4) { panel.pylon(it) }.filter { it != NO_PYLON }

    /** The sides of the mission's area: two to the right of the middle and two above it. On the radar these are east and north. */
    val border = intArrayOf(panel.west, panel.eastEdge, panel.south, panel.northEdge)
    val order = WingOrder.entries[panel.order]
    val specialWeapons = panel.specialWeapons

    inner class Mark(index: Int) {
        val right = panel.right(index)
        val up = panel.up(index)
        private val sort = SkyMark.entries[panel.kind(index)]
        val beyond = sort == SkyMark.Beyond
        val frame = sort == SkyMark.Frame

        /** Of a frame this is what is in it, and of one that is beyond the radar what waits there. */
        val kind = if (beyond || frame) SkyMark.entries[panel.turn(index) and 7] else sort

        /** Clockwise from up, in degrees. */
        val turn = panel.turn(index) * 22.5f
        val onGround = panel.onGround(index)
        val chosen = panel.chosen(index)
        val goal = panel.goal(index)
    }

    val marks = List(panel.nearby) { Mark(it) }

    /** What a radar of the foes sees, in whole pixels of the game. On the radar it is [SQUEEZED]. */
    inner class Ring(index: Int) {
        private val at = panel.nearby + index
        val right = panel.right(at)
        val up = panel.up(at)
        val radius = panel.radius(at)
    }

    val rings = List(panel.rings) { Ring(it) }

    companion object {
        const val NO_PYLON = 0xff

        /** How much narrower the game's radar draws its rings than high. */
        const val SQUEEZED = 52f / 64

        /** The radar's sides, how far it shows ahead and behind, and half a side of the map. */
        const val SIDE = 520
        const val AHEAD = 800
        const val BEHIND = 480
        const val MAP = 870

        /** What [Field.Reach] is long. */
        const val REACH = 760
    }
}
