// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Weapons] of Ratchet & Clank, which its reader keeps in place of the positions. */
internal class Gun(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE
    val left = v.values[at] ushr 16

    /** 0 for a weapon that needs no rounds. */
    val most = v.values[at] and 0xffff

    /** Its number in the game. */
    val number = v.values[at + 1] ushr 16

    /** The first is 1. */
    val version = v.values[at + 1] ushr 8 and 0xff

    /** How far it is to the next version in percent, or 100 at the last. */
    val progress = v.values[at + 1] and 0xff
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 2
    }
}
