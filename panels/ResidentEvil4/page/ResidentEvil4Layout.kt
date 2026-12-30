// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Weapons] items in the attaché case of Resident Evil 4, which its reader keeps in place of the positions. */
internal class CaseItem(v: GamePanelFrame, index: Int) {

    /** Its number in the game. */
    val number = ResidentEvil4Frame(v).itemNumber(index)

    /** How many there are, or the rounds in a weapon. */
    val count = ResidentEvil4Frame(v).count(index)

    /** Its upper left square in the case. */
    val column = ResidentEvil4Frame(v).column(index)
    val row = ResidentEvil4Frame(v).row(index)

    /** Quarters of a turn clockwise. */
    val quarters = ResidentEvil4Frame(v).quarters(index)

    /** Whether its left and right were changed before that. */
    val mirrored = ResidentEvil4Frame(v).mirrored(index)
    val inHand = ResidentEvil4Frame(v).selected == index
}
