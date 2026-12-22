// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class JoyConTest {
    @Test fun bothHalvesAreRecognised() {
        assertTrue(JoyCon.isHalf(0x057E, 0x2006))
        assertTrue(JoyCon.isHalf(0x057E, 0x2007))
        assertTrue(JoyCon.isHalf(0x057E, 0x200E))
    }

    // Two of these are two players. Treated as Joy-Cons, both played as player 1 (#822).
    @Test fun aProControllerIsNotAHalf() {
        assertFalse(JoyCon.isHalf(0x057E, 0x2009))
    }

    @Test fun anotherVendorsPadIsNotAHalf() {
        assertFalse(JoyCon.isHalf(0x054C, 0x2006))
    }
}
