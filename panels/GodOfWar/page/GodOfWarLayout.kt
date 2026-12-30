// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** One of the [Field.Weapons] of the first God of War, which its reader keeps in place of the positions. */
internal class Relic(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE

    /** The first is 1, and 0 stands for one the player does not have. */
    val level = v.values[at]

    /** The red orbs still missing for the next level. */
    val missing = v.values[at + 1]

    /** What the next level costs altogether, or 0 at the last. */
    val cost = v.values[at + 2]
    val inHand = v[Field.Selected] == index || v[Field.Spell] == index

    companion object {
        const val SIZE = 3
    }
}
