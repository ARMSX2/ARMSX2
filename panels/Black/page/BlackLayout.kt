// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import java.util.Locale

/** One of the [Field.Weapons] he carries in Black, which its reader keeps in place of the positions. */
internal class BlackWeapon(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE

    /** The rounds in it, and at most. */
    val loaded = v.values[at] ushr 16
    val magazine = v.values[at] and 0xffff

    /** The rounds he carries for it. */
    val spare = v.values[at + 1] ushr 16

    val hasSuppressor = v.values[at + 1] and 2 != 0
    val suppressed = v.values[at + 1] and 4 != 0

    /** What the picture of its kind is called. */
    val picture = "weapon${v.values[at + 1] ushr 8 and 0xff}"
    val name = v.utf8(index * SIZE + 2, SIZE - 2).uppercase(Locale.ROOT).ifEmpty { "WEAPON" }
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 7
    }
}
