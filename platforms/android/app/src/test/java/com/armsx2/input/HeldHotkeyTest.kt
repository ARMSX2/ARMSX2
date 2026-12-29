package com.armsx2.input

import com.armsx2.input.ControllerMappings.SysHotkey
import org.junit.Assert.assertEquals
import org.junit.Test

/** A hotkey's button held for two seconds: Android repeats its press about every 50 ms. */
class HeldHotkeyTest {
    private val aimed = mutableListOf<Boolean>()
    private var presses = 0

    private fun event(h: SysHotkey, down: Boolean, repeatCount: Int) =
        hotkeyKeyEvent(h, down, repeatCount, aim = { aimed += it }) { presses++ }

    private fun hold(h: SysHotkey) {
        for (repeat in 0..40) event(h, down = true, repeatCount = repeat)
        event(h, down = false, repeatCount = 0)
    }

    @Test
    fun everyHotkeyActsOnce() {
        val acted = (SysHotkey.entries - SysHotkey.GYRO_HOLD).associateWith { presses = 0; hold(it); presses }

        assertEquals(emptyMap<SysHotkey, Int>(), acted.filterValues { it != 1 })
        assertEquals(emptyList<Boolean>(), aimed)
    }

    @Test
    fun theGyroHoldFollowsTheButton() {
        event(SysHotkey.GYRO_HOLD, down = true, repeatCount = 0)
        event(SysHotkey.GYRO_HOLD, down = true, repeatCount = 1)
        assertEquals(listOf(true), aimed)

        event(SysHotkey.GYRO_HOLD, down = false, repeatCount = 0)
        assertEquals(listOf(true, false), aimed)
        assertEquals(0, presses)
    }

    @Test
    fun aSecondPressActsAgain() {
        hold(SysHotkey.TEXTURE_DUMP)
        hold(SysHotkey.TEXTURE_DUMP)

        assertEquals(2, presses)
    }
}
