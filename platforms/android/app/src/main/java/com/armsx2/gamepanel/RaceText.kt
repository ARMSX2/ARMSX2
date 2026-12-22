// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import java.util.Locale
import kotlin.math.abs

/** The numbers of a race as the panel writes them, apart from Android so that they can be tested. */
internal object RaceText {
    // GamePanels::RaceDisplay, NO_TIME and NO_GAP.
    const val RANK = 1
    const val LAP = 2
    const val CLOCK = 4
    const val LAST = 8
    const val BEST = 16
    const val NO_TIME = -1
    const val NO_GAP = Int.MIN_VALUE

    /** Whether this event has [what] on the game's own display. */
    fun shows(v: GamePanelFrame, what: Int): Boolean = v[Field.Shown] and what != 0

    /** A time in milliseconds, written as the game does. */
    fun time(ms: Int): String =
        if (ms < 0) "-'--.---" else String.format(Locale.ROOT, "%d'%02d.%03d", ms / 60000, ms / 1000 % 60, ms % 1000)

    fun gear(gear: Int): String = if (gear == 0) "R" else gear.toString()

    /** A distance in hundredths of a metre, to the nearest metre and without its sign. */
    fun gap(hundredths: Int): String = if (hundredths == NO_GAP) "—" else "${(abs(hundredths) + 50) / 100} m"

    /** How far it is to the next car in front and to the one behind. */
    fun ahead(v: GamePanelFrame): Int = gaps(v).filter { it > 0 }.minOrNull() ?: NO_GAP
    fun behind(v: GamePanelFrame): Int = gaps(v).filter { it <= 0 }.maxOrNull() ?: NO_GAP

    /** The gaps of the other cars that have one. The player's own car is the first. */
    private fun gaps(v: GamePanelFrame): List<Int> =
        (1 until v[Field.Nearby]).map { v.values[Field.Points.ordinal + 2 * it + 1] }.filter { it != NO_GAP }
}
