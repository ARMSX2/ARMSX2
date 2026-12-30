// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Nearby] marks of the maps of Jak II and Jak 3, which its reader keeps in place of the positions. */
internal class JakMark(v: GamePanelFrame, index: Int) {

    /** Its place from the middle of the map, in the map's pixels. */
    val x = JakFrame(v).markX(index) / 16f
    val y = JakFrame(v).markY(index) / 16f

    /** Whether it is a guard whose field of view the small map shows. */
    val cone = JakFrame(v).cone(index)
    val facing = JakFrame(v).heading(index)
    val length = JakFrame(v).length(index)

    /** Whether it is farther away than the game's small map reaches, in this direction. */
    val beyond = !cone && JakFrame(v).beyond(index)

    /** The number of the game's sign, and the colour it is drawn in. */
    val sign = JakFrame(v).sign(index)
    val color = if (cone) WIDE.fold(0) { c, bit -> c shl 8 or (JakFrame(v).coneColour(index) ushr bit and 15) * 17 } else JakFrame(v).colour(index) or (255 shl 24)

    companion object {
        private val WIDE = intArrayOf(8, 4, 0)
    }
}
