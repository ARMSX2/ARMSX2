// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.common

import android.view.MotionEvent
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** A controller drives the menus from the moment its left stick moves the selection. */
class PadInputTest {
    private val xy = MotionEvent.AXIS_X to MotionEvent.AXIS_Y

    @Before
    @After
    fun touched() {
        PadInput.active.value = false
    }

    private fun motion(vararg axes: Pair<Int, Float>, leftStick: Pair<Int, Int> = xy) =
        PadInput.onAxes(leftStick) { axes.toMap()[it] ?: 0f }

    @Test
    fun theSelectionNeverMovesUnseen() {
        for (x in -20..20) for (y in -20..20) {
            touched()
            val (px, py) = x / 20f to y / 20f
            motion(MotionEvent.AXIS_X to px, MotionEvent.AXIS_Y to py)
            assertEquals("$px, $py", PadInput.stickDirection(px, py) != (0 to 0), PadInput.active.value)
        }
    }

    @Test
    fun aLightPushMovesTheSelectionAndARestingStickDoesNot() {
        assertEquals(0 to 0, PadInput.stickDirection(0.15f, -0.15f))
        assertEquals(1 to 0, PadInput.stickDirection(0.25f, 0.1f))
        assertEquals(-1 to 0, PadInput.stickDirection(-0.25f, 0.1f))
        assertEquals(0 to 1, PadInput.stickDirection(0.1f, 0.25f))
        assertEquals(0 to -1, PadInput.stickDirection(0.3f, -0.4f))
    }

    @Test
    fun thePushThatTakesOverFromTouchIsTheOnlyFirstOne() {
        motion(MotionEvent.AXIS_Y to 0.3f)
        assertTrue(PadInput.justActivated)

        motion(MotionEvent.AXIS_Y to 0.9f)
        assertTrue(PadInput.active.value)
        assertFalse(PadInput.justActivated)
    }

    @Test
    fun aLeftStickOnOtherAxesCountsWhereItIs() {
        val moved = MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
        motion(MotionEvent.AXIS_X to 0.3f, leftStick = moved)
        assertFalse(PadInput.active.value)

        motion(MotionEvent.AXIS_RY to 0.3f, leftStick = moved)
        assertTrue(PadInput.active.value)
    }

    @Test
    fun theRightStickAndTheTriggersCountFromHalfWay() {
        for (axis in listOf(MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER)) {
            touched()
            motion(axis to 0.4f)
            assertFalse(PadInput.active.value)
            motion(axis to 0.6f)
            assertTrue(PadInput.active.value)
        }
    }
}
