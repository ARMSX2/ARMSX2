// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.view.MotionEvent
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class AxisMappingTest {
    private val signed = AxisResolver.Range(-1f, 1f)
    private val unsigned = AxisResolver.Range(0f, 1f)

    // An Xbox clone without a layout file: right stick on RX/RY, triggers on Z/RZ from -1 to 1.
    private val clonePicks = AxisResolver.Overrides(
        rightX = MotionEvent.AXIS_RX, rightY = MotionEvent.AXIS_RY,
        leftTrigger = MotionEvent.AXIS_Z, rightTrigger = MotionEvent.AXIS_RZ,
    )

    @Before fun setUp() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
    }

    // Z/RZ is that clone's triggers and the right stick of nearly every other pad. Read there as a
    // trigger, a stick at rest a hair off centre is L2 half pressed.
    @Test fun picksStayWithTheirController() {
        AxisMapping.set("clone", clonePicks)
        val standard = AxisResolver.Device(
            mapOf(
                MotionEvent.AXIS_X to signed, MotionEvent.AXIS_Y to signed,
                MotionEvent.AXIS_Z to signed, MotionEvent.AXIS_RZ to signed,
                MotionEvent.AXIS_LTRIGGER to unsigned, MotionEvent.AXIS_RTRIGGER to unsigned,
            ),
            descriptor = "built-in",
        )
        val r = AxisResolver.resolve(standard, AxisMapping.overrides(standard.descriptor))
        assertEquals(MotionEvent.AXIS_Z, r.rightX)
        assertEquals(MotionEvent.AXIS_RZ, r.rightY)
        assertEquals(MotionEvent.AXIS_LTRIGGER, r.leftTrigger)
        assertEquals(MotionEvent.AXIS_RTRIGGER, r.rightTrigger)
        assertTrue(AxisResolver.duplicates(r).isEmpty())
        assertEquals(clonePicks, AxisMapping.overrides("clone"))
    }

    @Test fun picksComeBackFromThePreferences() {
        val picks = clonePicks.copy(leftX = MotionEvent.AXIS_X)
        AxisMapping.set("saved", picks)
        val saved = MainActivityRuntime.prefs.all.entries.single()
        // Another controller's entry with the same value: not in memory, so it has to be read.
        MainActivityRuntime.prefs.edit().putString(saved.key.replace("saved", "read"), saved.value as String).apply()
        assertEquals(picks, AxisMapping.overrides("read"))
    }

    @Test fun everythingOnAutoLeavesNothingBehind() {
        AxisMapping.set("reset", clonePicks)
        AxisMapping.set("reset", AxisResolver.Overrides())
        assertTrue(MainActivityRuntime.prefs.all.isEmpty())
        assertEquals(AxisResolver.Overrides(), AxisMapping.overrides("reset"))
    }

    @Test fun aValueThatIsNotPicksIsAuto() {
        for (saved in listOf(null, "", "0", "0,1,11,14,17", "0,1,11,14,17,x", "0,1,11,14,17,18,22"))
            assertEquals(saved, AxisResolver.Overrides(), AxisResolver.Overrides.decode(saved))
    }

    // A device Android does not know (a pad the USB takeover drives) has no picks of its own.
    @Test fun noDescriptorIsAuto() {
        assertEquals(AxisResolver.Overrides(), AxisMapping.overrides(null))
    }
}
