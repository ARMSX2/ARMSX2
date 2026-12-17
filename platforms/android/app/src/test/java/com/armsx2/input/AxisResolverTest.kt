// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.view.MotionEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AxisResolverTest {
    private val signed = AxisResolver.Range(-1f, 1f)
    private val unsigned = AxisResolver.Range(0f, 1f)

    private fun dev(vararg axes: Pair<Int, AxisResolver.Range>, vendorId: Int = 0) =
        AxisResolver.Device(axes.toMap(), vendorId)

    private val none = AxisResolver.Overrides()

    // Guards the whole file: if the MotionEvent constants ever stop inlining in JVM unit tests
    // (the mockable android.jar), these would read 0 and every mapping below would silently lie.
    @Test fun motionEventConstantsAreInlined() {
        assertEquals(0, MotionEvent.AXIS_X)
        assertEquals(1, MotionEvent.AXIS_Y)
        assertEquals(11, MotionEvent.AXIS_Z)
        assertEquals(12, MotionEvent.AXIS_RX)
        assertEquals(13, MotionEvent.AXIS_RY)
        assertEquals(14, MotionEvent.AXIS_RZ)
        assertEquals(17, MotionEvent.AXIS_LTRIGGER)
        assertEquals(18, MotionEvent.AXIS_RTRIGGER)
        assertEquals(23, MotionEvent.AXIS_BRAKE)
        assertEquals(22, MotionEvent.AXIS_GAS)
    }

    // (a) A signed trigger axis rests at -1; travel must still read 0 at rest and 1 at full press.
    @Test fun signedTriggerNormalisesToZeroToOne() {
        assertEquals(0f, AxisResolver.normalizeTrigger(-1f, signed), 1e-4f)
        assertEquals(0.75f, AxisResolver.normalizeTrigger(0.5f, signed), 1e-4f)
        assertEquals(1f, AxisResolver.normalizeTrigger(1f, signed), 1e-4f)
    }

    // (a) Android reports 0 on every axis until the pad sends a change; on a -1..1 axis that
    // initial 0 means released, not half pressed.
    @Test fun signedTriggerInitialZeroIsReleased() {
        assertEquals(0f, AxisResolver.normalizeTrigger(0f, signed), 1e-4f)
    }

    // (a) A 0..1 trigger axis passes straight through, and anything past the ends clamps.
    @Test fun unsignedTriggerPassesThroughAndClamps() {
        assertEquals(0f, AxisResolver.normalizeTrigger(0f, unsigned), 1e-4f)
        assertEquals(0.5f, AxisResolver.normalizeTrigger(0.5f, unsigned), 1e-4f)
        assertEquals(1f, AxisResolver.normalizeTrigger(1f, unsigned), 1e-4f)
        assertEquals(0f, AxisResolver.normalizeTrigger(-0.4f, unsigned), 1e-4f)
        assertEquals(1f, AxisResolver.normalizeTrigger(1.4f, unsigned), 1e-4f)
    }

    // (b) Picking only Right Stick X must take effect on its own; Y keeps the pad's detected axis.
    @Test fun singleRightStickXOverrideTakesEffectAlone() {
        // Z/RZ are signed sticks here, so Auto resolves the right stick to Z/RZ (not RX/RY).
        val d = dev(
            MotionEvent.AXIS_X to signed,
            MotionEvent.AXIS_Y to signed,
            MotionEvent.AXIS_Z to signed,
            MotionEvent.AXIS_RZ to signed,
            MotionEvent.AXIS_RX to signed,
            MotionEvent.AXIS_RY to signed,
        )
        val r = AxisResolver.resolve(d, none.copy(rightX = MotionEvent.AXIS_RX))
        assertEquals(MotionEvent.AXIS_RX, r.rightX)
        assertEquals(MotionEvent.AXIS_RZ, r.rightY)
    }

    // (b) The symmetric case: only Right Stick Y overridden.
    @Test fun singleRightStickYOverrideTakesEffectAlone() {
        val d = dev(
            MotionEvent.AXIS_Z to signed,
            MotionEvent.AXIS_RZ to signed,
            MotionEvent.AXIS_RX to signed,
            MotionEvent.AXIS_RY to signed,
        )
        val r = AxisResolver.resolve(d, none.copy(rightY = MotionEvent.AXIS_RY))
        assertEquals(MotionEvent.AXIS_Z, r.rightX)
        assertEquals(MotionEvent.AXIS_RY, r.rightY)
    }

    // Auto detection is unchanged: when RZ is really a trigger, the right stick falls to RX/RY.
    @Test fun autoRightStickUsesRxRyWhenRzIsATrigger() {
        val d = dev(
            MotionEvent.AXIS_RX to signed,
            MotionEvent.AXIS_RY to signed,
            MotionEvent.AXIS_RZ to unsigned,
        )
        val r = AxisResolver.resolve(d, none)
        assertEquals(MotionEvent.AXIS_RX, r.rightX)
        assertEquals(MotionEvent.AXIS_RY, r.rightY)
    }

    // (c) A pick the pad does not expose falls back to the pad's own auto choice instead of
    // leaving the control dead on another pad.
    @Test fun missingStickPickFallsBackToAuto() {
        val d = dev(MotionEvent.AXIS_Z to signed, MotionEvent.AXIS_RZ to signed)
        val r = AxisResolver.resolve(d, none.copy(rightX = MotionEvent.AXIS_RX))
        assertEquals(MotionEvent.AXIS_Z, r.rightX)
        assertEquals(MotionEvent.AXIS_RZ, r.rightY)
    }

    @Test fun missingTriggerPickFallsBackToAuto() {
        val d = dev(MotionEvent.AXIS_RZ to unsigned)
        assertEquals(
            MotionEvent.AXIS_RZ,
            AxisResolver.resolve(d, none.copy(rightTrigger = MotionEvent.AXIS_LTRIGGER)).rightTrigger,
        )
    }

    // A trigger pick the pad does expose is honoured.
    @Test fun presentTriggerOverrideIsHonoured() {
        val d = dev(MotionEvent.AXIS_RZ to unsigned)
        assertEquals(
            MotionEvent.AXIS_RZ,
            AxisResolver.resolve(d, none.copy(rightTrigger = MotionEvent.AXIS_RZ)).rightTrigger,
        )
    }

    // Auto trigger detection still finds a plain Z/RZ trigger.
    @Test fun autoTriggerFindsZRzTrigger() {
        val d = dev(
            MotionEvent.AXIS_Z to unsigned,
            MotionEvent.AXIS_RZ to unsigned,
        )
        val r = AxisResolver.resolve(d, none)
        assertEquals(MotionEvent.AXIS_Z, r.leftTrigger)
        assertEquals(MotionEvent.AXIS_RZ, r.rightTrigger)
    }

    // (d) One axis quietly feeding two controls is reported, naming both.
    @Test fun duplicateAxisIsDetected() {
        val d = dev(MotionEvent.AXIS_RZ to unsigned)
        val r = AxisResolver.resolve(
            d,
            none.copy(rightY = MotionEvent.AXIS_RZ, rightTrigger = MotionEvent.AXIS_RZ),
        )
        val hit = AxisResolver.duplicates(r).single()
        assertEquals(MotionEvent.AXIS_RZ, hit.first)
        assertEquals(listOf(AxisResolver.Slot.RightY, AxisResolver.Slot.RightTrigger), hit.second)
    }

    @Test fun distinctAxesHaveNoDuplicate() {
        val d = dev(
            MotionEvent.AXIS_X to signed,
            MotionEvent.AXIS_Y to signed,
            MotionEvent.AXIS_Z to signed,
            MotionEvent.AXIS_RZ to signed,
        )
        assertTrue(AxisResolver.duplicates(AxisResolver.resolve(d, none)).isEmpty())
    }

    // (e) Trigger hand-over: picking an axis a trigger already uses hands that trigger back to Auto.
    @Test fun pickingATriggerAxisHandsTheOtherBackToAuto() {
        var o = AxisResolver.applyPick(none, AxisResolver.Slot.RightTrigger, MotionEvent.AXIS_RZ)
        assertEquals(MotionEvent.AXIS_RZ, o.rightTrigger)
        o = AxisResolver.applyPick(o, AxisResolver.Slot.LeftTrigger, MotionEvent.AXIS_RZ)
        assertEquals(MotionEvent.AXIS_RZ, o.leftTrigger)
        assertEquals(AxisResolver.AUTO, o.rightTrigger)
    }

    // (e) The hand-over is not trigger-only: a stick and a trigger cannot share an explicit axis.
    @Test fun pickingAcrossStickAndTriggerHandsBack() {
        var o = AxisResolver.applyPick(none, AxisResolver.Slot.RightX, MotionEvent.AXIS_RX)
        o = AxisResolver.applyPick(o, AxisResolver.Slot.LeftX, MotionEvent.AXIS_RX)
        assertEquals(MotionEvent.AXIS_RX, o.leftX)
        assertEquals(AxisResolver.AUTO, o.rightX)
    }

    // AXIS_X is 0, so it must be storable as an explicit choice separate from Auto (-1).
    @Test fun pickingAxisXPinsAxisZero() {
        val o = AxisResolver.applyPick(none, AxisResolver.Slot.RightX, MotionEvent.AXIS_X)
        assertEquals(MotionEvent.AXIS_X, o.rightX)
        assertEquals(MotionEvent.AXIS_X, o.get(AxisResolver.Slot.RightX))
        assertTrue(o.rightX != AxisResolver.AUTO)
    }

    // Picking Auto clears only that control and hands nothing back.
    @Test fun pickingAutoClearsOnlyThatSlot() {
        val start = none.copy(leftX = MotionEvent.AXIS_RX, rightX = MotionEvent.AXIS_RY)
        val o = AxisResolver.applyPick(start, AxisResolver.Slot.LeftX, AxisResolver.AUTO)
        assertEquals(AxisResolver.AUTO, o.leftX)
        assertEquals(MotionEvent.AXIS_RY, o.rightX)
    }

    // What Android reports for a pad xpad.c drives under Generic.kl (read off an RG 476H with a uinput
    // pad): sticks with a flat of 128 in 32767, triggers 0..1023 scaled to -1..1 with none.
    private fun xboxClone() = AxisResolver.Device(
        mapOf(
            MotionEvent.AXIS_X to AxisResolver.Range(-1f, 1f, 0.00391f),
            MotionEvent.AXIS_Y to AxisResolver.Range(-1f, 1f, 0.00391f),
            MotionEvent.AXIS_RX to AxisResolver.Range(-1f, 1f, 0.00391f),
            MotionEvent.AXIS_RY to AxisResolver.Range(-1f, 1f, 0.00391f),
            MotionEvent.AXIS_Z to signed, MotionEvent.AXIS_RZ to signed,
            MotionEvent.AXIS_HAT_X to signed, MotionEvent.AXIS_HAT_Y to signed,
        ),
        vendorId = 0x20D6,
    )

    @Test fun autoFindsAnXboxClonesStickAndTriggers() {
        val d = xboxClone()
        val r = AxisResolver.resolve(d, none)
        assertEquals(MotionEvent.AXIS_RX, r.rightX)
        assertEquals(MotionEvent.AXIS_RY, r.rightY)
        assertEquals(MotionEvent.AXIS_Z, r.leftTrigger)
        assertEquals(MotionEvent.AXIS_RZ, r.rightTrigger)
        assertEquals(MotionEvent.AXIS_Z, AxisResolver.scaledTriggerAxis(d, true, AxisResolver.AUTO))
        assertTrue(AxisResolver.duplicates(r).isEmpty())
    }

    // The same axes from the HID driver, which gives each of them the same flat: a right stick on Z/RZ.
    @Test fun aHidPadWithTheSameAxesKeepsItsRightStick() {
        val axis = AxisResolver.Range(-1f, 1f, 0.11765f)
        val d = AxisResolver.Device(xboxClone().ranges.mapValues { (a, r) ->
            if (a == MotionEvent.AXIS_HAT_X || a == MotionEvent.AXIS_HAT_Y) r else axis
        })
        val r = AxisResolver.resolve(d, none)
        assertEquals(MotionEvent.AXIS_Z, r.rightX)
        assertEquals(MotionEvent.AXIS_RZ, r.rightY)
        assertEquals(-1, r.leftTrigger)
        assertEquals(AxisResolver.AUTO, AxisResolver.scaledTriggerAxis(d, true, AxisResolver.AUTO))
    }

    // A driver that declares no dead zones at all says nothing about which axis is a trigger.
    @Test fun aPadWithNoDeadZonesKeepsItsRightStick() {
        val d = AxisResolver.Device(xboxClone().ranges.mapValues { signed })
        assertEquals(MotionEvent.AXIS_Z, AxisResolver.resolve(d, none).rightX)
    }

    @Test fun aPickBeatsTheXboxCloneRule() {
        val r = AxisResolver.resolve(xboxClone(), none.copy(rightX = MotionEvent.AXIS_Z, leftTrigger = MotionEvent.AXIS_RX))
        assertEquals(MotionEvent.AXIS_Z, r.rightX)
        assertEquals(MotionEvent.AXIS_RY, r.rightY)
        assertEquals(MotionEvent.AXIS_RX, r.leftTrigger)
    }
}
