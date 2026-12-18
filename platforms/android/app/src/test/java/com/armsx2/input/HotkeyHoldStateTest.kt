package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HotkeyHoldStateTest {
    @Test fun sameBindingOnTwoPadsIsReleasedByItsOwnDevice() {
        val hold = HotkeyHoldState()
        hold.start(1001, 109, deviceId = 8)
        assertFalse(hold.release(1001, deviceId = 9))
        hold.start(1001, 109, deviceId = 9)
        assertFalse(hold.clear(deviceId = 8))
        assertTrue(hold.release(109, deviceId = 9))
        assertFalse(hold.release(1001, deviceId = 9))
    }

    @Test fun repeatedDownDoesNotRequireMultipleReleases() {
        val hold = HotkeyHoldState()
        repeat(3) { hold.start(104, null) }
        assertTrue(hold.release(104))
        assertFalse(hold.release(104))
    }

    @Test fun settingsReapplyUsesTheLiveHoldAndLatestSpeed() {
        val speed = SpeedHotkeys()
        speed.hold.start(104, null)
        assertEquals(1, speed.mode(limited = true, unlimitedTurbo = false))
        assertEquals(3, speed.mode(limited = true, unlimitedTurbo = true))
        assertEquals(1, speed.mode(limited = true, unlimitedTurbo = false))
        speed.hold.clear()
        assertEquals(0, speed.mode(limited = true, unlimitedTurbo = false))
    }

    @Test fun finiteHoldDoesNotSlowUnlimitedOrClearALatch() {
        val speed = SpeedHotkeys()
        assertEquals(3, speed.mode(limited = false, unlimitedTurbo = false))
        speed.hold.start(104, null)
        assertEquals(3, speed.mode(limited = false, unlimitedTurbo = false))
        speed.toggle(SpeedHotkeys.Toggle.FAST)
        speed.hold.start(104, null)
        speed.hold.release(104)
        assertEquals(1, speed.mode(limited = true, unlimitedTurbo = false))
    }

    @Test fun releaseRestoresSlowMotionUnlessHardcoreBecameActive() {
        val speed = SpeedHotkeys()
        speed.toggle(SpeedHotkeys.Toggle.SLOW)
        speed.hold.start(104, null)
        assertEquals(1, speed.mode(true, false))
        speed.hold.release(104)
        assertEquals(2, speed.mode(true, false))
        speed.hold.start(104, null)
        speed.hold.clear()
        assertEquals(0, speed.mode(true, false, hardcore = true))
        assertEquals(0, speed.mode(true, false))
    }

    @Test fun explicitChoiceCancelsHoldAndIgnoresLateRelease() {
        val speed = SpeedHotkeys()
        speed.hold.start(104, null)
        speed.toggle(SpeedHotkeys.Toggle.SLOW)
        assertFalse(speed.hold.release(104))
        assertEquals(2, speed.mode(true, false))
        speed.reset()
        assertEquals(0, speed.mode(true, false))
    }

    @Test fun releasingASecondBindingDoesNotEndTheFirstHold() {
        val hold = HotkeyHoldState()
        hold.start(mainKey = 102, modifierKey = null)
        hold.start(mainKey = 1000, modifierKey = null)
        assertFalse(hold.release(1000))
        assertTrue(hold.active)
        assertTrue(hold.release(102))
    }

    @Test fun comboStopsWhenModifierIsReleasedFirst() {
        val hold = HotkeyHoldState()
        hold.start(mainKey = 102, modifierKey = 109)
        assertFalse(hold.release(104))
        assertTrue(hold.release(109))
        assertFalse(hold.release(102))
    }

    @Test fun comboStopsWhenMainKeyIsReleasedFirst() {
        val hold = HotkeyHoldState()
        hold.start(mainKey = 102, modifierKey = 109)
        assertTrue(hold.release(102))
        assertFalse(hold.release(109))
    }

    @Test fun singleKeyHoldAndReset() {
        val hold = HotkeyHoldState()
        assertFalse(hold.active)
        hold.start(mainKey = 102, modifierKey = null)
        assertTrue(hold.active)
        assertTrue(hold.release(102))
        assertFalse(hold.active)
        hold.start(mainKey = 102, modifierKey = 109)
        hold.clear()
        assertFalse(hold.active)
        assertFalse(hold.release(109))
    }
}
