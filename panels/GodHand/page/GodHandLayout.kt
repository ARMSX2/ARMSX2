// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Nearby] marks on the radar of God Hand, which its reader keeps after the moves. */
internal class HandMark(v: GamePanelFrame, index: Int) {

    /** How far it is to the right of the player and ahead of him, where 1 is as far as the radar goes. */
    val right = GodHandFrame(v).right(index) / 1000f
    val ahead = GodHandFrame(v).ahead(index) / 1000f

    /** How strongly the game draws it, at most [FULL]: less for one much higher up or lower down. */
    val strength = GodHandFrame(v).strength(index)

    /** The game's number for its picture. From [RIM] on it is farther away than the radar goes, and only its direction counts. */
    val kind = GodHandFrame(v).kind(index)

    companion object {
        const val STAR = 1
        const val RIM = 8
        const val FULL = 63
    }
}
