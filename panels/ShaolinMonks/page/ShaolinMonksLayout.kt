// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the players of Shaolin Monks: GamePanels::MonksFighter, in its order. */
internal class MonksFighter(private val v: GamePanelFrame, private val index: Int) {
    private fun value(at: Int) = v.values[Field.Points.ordinal + index * SIZE + at]

    val who = value(0)
    val name = NAMES[who.coerceIn(0, NAMES.size - 1)]

    /** The level of a kind of special move, by its button. */
    fun level(button: Int): Int = value(1) ushr button * 4 and 15
    fun hasCombo(number: Int): Boolean = value(1) ushr 16 + number and 1 != 0
    fun found(fatality: Int): Boolean = value(2) ushr fatality and 1 != 0
    val energy = value(3)
    val rage = value(4)

    /** How many times [FULL_PART] of [rage] he can have. */
    val parts = value(5).coerceIn(0, 3)
    val experience = value(6)
    val bestCombo = value(7)
    val onMap = value(8) != 0

    /** His place in pixels of the map from its centre. */
    val east = value(9) / 100f
    val north = value(10) / 100f
    val facing = value(11)

    companion object {
        const val SIZE = 12
        const val FULL_PART = 400
        private val NAMES = arrayOf("Liu Kang", "Kung Lao", "Sub-Zero", "Scorpion")
    }
}

/** One of the [Field.Nearby] icons on the map of Shaolin Monks, which its reader keeps after the players. */
internal class MonksMark(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + 2 * MonksFighter.SIZE + index]
    val kind = bits ushr 28
    val east = (bits shl 4 shr 18) / 100f
    val north = (bits shl 18 shr 18) / 100f
}

/** A row of the picture "moves" of Shaolin Monks: GamePanels::MonksMove. */
internal class MonksMove(row: IntArray) {
    val who = row[0] and 15
    val kind = row[0] ushr 4 and 15

    /** For a special move the kind of it, which goes by its button. */
    val button = row[0] ushr 8 and 15

    /** The level of a special move, from 0, or the number of a combo or a fatality. */
    val number = row[0] ushr 12 and 15
    val cost = row[0] ushr 16
    val name = text(row, 1, 6)

    /** As the game writes them, with a character for each of its signs. */
    val buttons = text(row, 7, 9)

    private fun text(row: IntArray, from: Int, size: Int) =
        String(CharArray(size * 4) { (row[from + it / 4] ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    companion object {
        const val SIZE = 16
        const val SPECIAL = 0
        const val COMBO = 1
        const val FATALITY = 2
    }
}
