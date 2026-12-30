// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Test

class KatamariFrameTest {
    @Test fun coordinatesKeepBothSigns() {
        val frame = GamePanelFrame()
        val last = KatamariFrame.OBJECTS - 1
        frame.values[Field.Points.ordinal + last] = 0x80007fff.toInt()
        val data = KatamariFrame(frame)
        assertEquals(-32768, data.right(last))
        assertEquals(32767, data.down(last))
    }
}
