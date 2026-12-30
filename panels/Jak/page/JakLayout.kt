// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Nearby] marks of the maps of Jak II and Jak 3, which its reader keeps in place of the positions. */
internal class JakMark(v: GamePanelFrame, index: Int) {
    private val look = v.values[Field.Points.ordinal + AT + index * SIZE + 1]

    /** Its place from the middle of the map, in the map's pixels. */
    val x = v.pointX(AT + index * SIZE) / 16f
    val y = v.pointY(AT + index * SIZE) / 16f

    /** Whether it is a guard whose field of view the small map shows. */
    val cone = look and 0x80 != 0
    val facing get() = look ushr 8 and 0x1ff
    val length get() = look and 0x7f

    /** Whether it is farther away than the game's small map reaches, in this direction. */
    val beyond = !cone && look and 0x40 != 0

    /** The number of the game's sign, and the colour it is drawn in. */
    val sign get() = look and 0x3f
    val color = if (cone) WIDE.fold(0) { c, bit -> c shl 8 or (look ushr bit and 15) * 17 } else look ushr 8 or (255 shl 24)

    companion object {
        const val TEXT = 4
        const val TEXT_SIZE = 24
        const val AT = TEXT + TEXT_SIZE
        const val SIZE = 2
        private val WIDE = intArrayOf(28, 24, 20)
    }
}
