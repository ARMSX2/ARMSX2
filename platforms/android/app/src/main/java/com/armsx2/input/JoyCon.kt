// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

/** Tells a Joy-Con half from Nintendo's other controllers, which share its vendor id. */
object JoyCon {
    private const val NINTENDO_VENDOR_ID = 0x057E
    private const val LEFT = 0x2006
    private const val RIGHT = 0x2007
    // Both halves report this one while they sit in the charging grip.
    private const val CHARGING_GRIP = 0x200E

    /** One half of a pair, which Android lists as an input device of its own. */
    fun isHalf(vendorId: Int, productId: Int): Boolean =
        vendorId == NINTENDO_VENDOR_ID &&
            (productId == LEFT || productId == RIGHT || productId == CHARGING_GRIP)
}
