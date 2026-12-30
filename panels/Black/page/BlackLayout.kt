// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import java.util.Locale

/** One of the [Field.Weapons] he carries in Black, which its reader keeps in place of the positions. */
internal class BlackWeapon(v: GamePanelFrame, index: Int) {

    /** The rounds in it, and at most. */
    val loaded = BlackFrame(v).loaded(index)
    val magazine = BlackFrame(v).magazine(index)

    /** The rounds he carries for it. */
    val spare = BlackFrame(v).spare(index)

    val hasSuppressor = BlackFrame(v).hasSuppressor(index)
    val suppressed = BlackFrame(v).suppressed(index)

    /** What the picture of its kind is called. */
    val picture = "weapon${BlackFrame(v).weaponKind(index)}"
    val name = BlackFrame(v).weaponName(index).uppercase(Locale.ROOT).ifEmpty { "WEAPON" }
    val inHand = BlackFrame(v).selected == index
}
