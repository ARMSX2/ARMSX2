// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Weapons] items in the attaché case of Resident Evil 4, which its reader keeps in place of the positions. */
internal class CaseItem(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + index]

    /** Its number in the game. */
    val number = bits and 0xff

    /** How many there are, or the rounds in a weapon. */
    val count = bits ushr 8 and 0x3ff

    /** Its upper left square in the case. */
    val column = bits ushr 18 and 15
    val row = bits ushr 22 and 7

    /** Quarters of a turn clockwise. */
    val quarters = bits ushr 25 and 3

    /** Whether its left and right were changed before that. */
    val mirrored = bits ushr 27 and 1 != 0
    val inHand = v[Field.Selected] == index
}
