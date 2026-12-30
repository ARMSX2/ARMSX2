// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the players of Shaolin Monks: GamePanels::MonksFighter, in its order. */
internal class MonksFighter(v: GamePanelFrame, private val index: Int) {
    private val panel = ShaolinMonksFrame(v)

    val who = panel.who(index)
    val name = NAMES[who.coerceIn(0, NAMES.size - 1)]

    /** The level of a kind of special move, by its button. */
    fun level(button: Int): Int = panel.moves(index) ushr button * 4 and 15
    fun hasCombo(number: Int): Boolean = panel.moves(index) ushr 16 + number and 1 != 0
    fun found(fatality: Int): Boolean = panel.found(index) ushr fatality and 1 != 0
    val energy = panel.energy(index)
    val rage = panel.rage(index)

    /** How many times [FULL_PART] of [rage] he can have. */
    val parts = panel.parts(index).coerceIn(0, 3)
    val experience = panel.experience(index)
    val bestCombo = panel.bestCombo(index)
    val onMap = panel.onMap(index) != 0

    /** His place in pixels of the map from its centre. */
    val east = panel.east(index) / 100f
    val north = panel.north(index) / 100f
    val facing = panel.facing(index)

    companion object {
        const val SIZE = ShaolinMonksFrame.SIZE
        const val FULL_PART = 400
        private val NAMES = arrayOf("Liu Kang", "Kung Lao", "Sub-Zero", "Scorpion")
    }
}

/** One of the [Field.Nearby] icons on the map of Shaolin Monks, which its reader keeps after the players. */
internal class MonksMark(v: GamePanelFrame, index: Int) {
    val kind = ShaolinMonksFrame(v).markKind(index)
    val east = ShaolinMonksFrame(v).markEast(index) / 100f
    val north = ShaolinMonksFrame(v).markNorth(index) / 100f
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
