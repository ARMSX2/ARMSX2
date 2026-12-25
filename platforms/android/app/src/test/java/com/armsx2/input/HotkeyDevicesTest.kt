package com.armsx2.input

import com.armsx2.input.ControllerMappings.SysHotkey
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Combos whose two buttons are on different input devices. */
class HotkeyDevicesTest {
    private val padA = 5
    private val padB = 6
    private val leftJoyCon = 7
    private val rightJoyCon = 8
    /** Where an app that remaps buttons sends its keys from. Android has no such input device. */
    private val remapper = 0
    private val volumeKeys = 3

    private val f1 = 131
    private val r1 = 103
    private val select = 109
    private val volumeUp = 24

    private val devices = HotkeyDevices { id ->
        when (id) {
            padA, padB -> id
            leftJoyCon, rightJoyCon -> 100
            else -> null
        }
    }

    /** Presses [key] on [deviceId] and returns the hotkey it sets off. */
    private fun press(deviceId: Int, key: Int, main: Int, modifier: Int): SysHotkey? {
        devices[deviceId].keys.add(key)
        val bindings = listOf(ControllerMappings.RuntimeHotkey(SysHotkey.SAVE_STATE, main, modifier))
        return ControllerMappings.matchHotkey(key, devices.heldWith(deviceId), bindings)
    }

    @Test fun aRemappedKeyMakesAComboWithAGamepadInEitherOrder() {
        assertNull(press(remapper, f1, main = r1, modifier = f1))
        assertEquals(SysHotkey.SAVE_STATE, press(padA, r1, main = r1, modifier = f1))
        devices.clear()
        assertNull(press(padA, r1, main = r1, modifier = f1))
        assertEquals(SysHotkey.SAVE_STATE, press(remapper, f1, main = r1, modifier = f1))
    }

    @Test fun aVolumeKeyMakesAComboWithEveryGamepad() {
        for (pad in listOf(padA, padB)) {
            devices.clear()
            assertNull(press(volumeKeys, volumeUp, main = r1, modifier = volumeUp))
            assertEquals(SysHotkey.SAVE_STATE, press(pad, r1, main = r1, modifier = volumeUp))
        }
    }

    @Test fun twoGamepadsDoNotMakeACombo() {
        assertNull(press(padA, select, main = r1, modifier = select))
        assertNull(press(padB, r1, main = r1, modifier = select))
        // Nor when a key that goes with both is held.
        assertNull(press(remapper, f1, main = r1, modifier = select))
        assertNull(press(padB, r1, main = r1, modifier = select))
        assertEquals(SysHotkey.SAVE_STATE, press(padA, r1, main = r1, modifier = select))
    }

    @Test fun theTwoJoyConsMakeACombo() {
        assertNull(press(leftJoyCon, select, main = r1, modifier = select))
        assertNull(press(padA, r1, main = r1, modifier = select))
        assertEquals(SysHotkey.SAVE_STATE, press(rightJoyCon, r1, main = r1, modifier = select))
    }

    @Test fun aReleasedKeyNoLongerMakesACombo() {
        press(remapper, f1, main = r1, modifier = f1)
        devices[remapper].keys.remove(f1)
        assertNull(press(padA, r1, main = r1, modifier = f1))
    }

    @Test fun aKeyHeldWhenTheAppLostFocusNoLongerMakesACombo() {
        press(remapper, f1, main = r1, modifier = f1)
        devices.cancel()
        assertNull(press(padA, r1, main = r1, modifier = f1))
    }

    @Test fun aHoldOverTwoDevicesEndsWithEitherButton() {
        for (last in listOf(remapper, padA)) for (released in listOf(remapper, padA)) {
            devices.clear()
            devices[remapper].keys.add(f1)
            devices[padA].keys.add(r1)
            val hold = HotkeyHoldState()
            hold.start(r1, f1, last, devices.partners(last, setOf(r1, f1)))
            assertFalse(hold.release(r1, padB))
            assertTrue(hold.active)
            assertTrue(hold.release(if (released == padA) r1 else f1, released))
        }
    }

    @Test fun aHoldOverTwoDevicesEndsWhenEitherIsDisconnected() {
        for (gone in listOf(remapper, padA)) {
            devices.clear()
            devices[remapper].keys.add(f1)
            devices[padA].keys.add(r1)
            devices[padB].keys.add(r1)
            val hold = HotkeyHoldState()
            hold.start(r1, f1, padA, devices.partners(padA, setOf(r1, f1)))
            assertFalse(hold.clear(padB))
            assertTrue(hold.clear(gone))
        }
    }
}
