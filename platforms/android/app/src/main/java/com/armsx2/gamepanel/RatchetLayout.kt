// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Weapons] of Ratchet & Clank, which its reader keeps in place of the positions. */
internal class Gun(v: GamePanelFrame, index: Int) {
    val left = RatchetFrame(v).left(index)

    /** 0 for a weapon that needs no rounds. */
    val most = RatchetFrame(v).most(index)

    /** Its number in the game. */
    val number = RatchetFrame(v).number(index)

    /** The first is 1. */
    val version = RatchetFrame(v).version(index)

    /** How far it is to the next version in percent, or 100 at the last. */
    val progress = RatchetFrame(v).progress(index)
    val inHand = RatchetFrame(v).selected == index

    companion object {
        const val SIZE = 2
    }
}
