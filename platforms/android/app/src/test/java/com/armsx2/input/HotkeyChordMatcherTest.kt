package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HotkeyChordMatcherTest {
    @Test fun cancelledStickCannotStartAnotherHoldUntilNeutral() {
        val buttons = HotkeyButtons()
        assertTrue(buttons.stickEdge(1001, pressed = true))
        buttons.cancel()
        assertFalse(buttons.stickEdge(1001, pressed = true))
        assertTrue(buttons.stickEdge(1001, pressed = false))
        assertFalse(buttons.stickEdge(1001, pressed = false))
        assertTrue(buttons.stickEdge(1001, pressed = true))
    }

    @Test fun lossOfFocusDropsTheChordAndReleasesKeyOwnership() {
        val buttons = HotkeyButtons()
        buttons.keys.add(select)
        buttons.triggerEdge(104, axis = false, down = true)
        buttons.cancel()
        assertTrue(buttons.keys.isEmpty())
        assertTrue(buttons.triggerEdge(104, axis = false, down = true))
    }

    @Test fun cancelledAxisStillReleasesItsTurboAndIgnoresDuplicateKey() {
        val buttons = HotkeyButtons()
        buttons.triggers.add(104)
        assertTrue(buttons.triggerEdge(104, axis = true, down = true))
        buttons.cancel()
        assertTrue(buttons.keys.isEmpty())
        assertFalse(buttons.triggerEdge(104, axis = false, down = true))
        assertFalse(buttons.triggerEdge(104, axis = false, down = false))
        buttons.triggers.remove(104)
        assertTrue(buttons.triggerEdge(104, axis = true, down = false))
        assertTrue(buttons.triggerEdge(104, axis = false, down = true))
    }

    @Test fun duplicateTriggerReportsHaveOneOwnerInEitherOrder() {
        for (axisFirst in listOf(true, false)) {
            val buttons = HotkeyButtons()
            assertTrue(buttons.triggerEdge(104, axisFirst, down = true))
            assertFalse(buttons.triggerEdge(104, !axisFirst, down = true))
            assertFalse(buttons.triggerEdge(104, !axisFirst, down = false))
            assertTrue(104 in buttons.keys)
            assertTrue(buttons.triggerEdge(104, axisFirst, down = false))
            assertFalse(104 in buttons.keys)
        }
    }

    @Test fun stickChordCanBeCompletedInEitherOrderOnTheSameDevice() {
        val stick = ControllerMappings.stickHotkeyKeyCode(true, ControllerMappings.StickDir.UP)
        val action = ControllerMappings.SysHotkey.FAST_FORWARD
        val binding = listOf(ControllerMappings.RuntimeHotkey(action, stick, select))
        for (last in listOf(stick, select)) {
            val first = if (last == select) stick else select
            val a = HotkeyButtons()
            val b = HotkeyButtons()
            a.keys.add(first)
            b.keys.add(last)
            assertNull(ControllerMappings.matchHotkey(last, b.keys, binding))
            a.keys.add(last)
            assertEquals(action, ControllerMappings.matchHotkey(last, a.keys, binding))
        }
    }

    private val select = 109
    private val r1 = 103
    private val bindings = listOf(
        ControllerMappings.RuntimeHotkey(ControllerMappings.SysHotkey.SAVE_STATE, r1, 0),
        ControllerMappings.RuntimeHotkey(ControllerMappings.SysHotkey.FAST_FORWARD, r1, select),
        ControllerMappings.RuntimeHotkey(ControllerMappings.SysHotkey.MENU, select, 0),
    )

    @Test fun comboActivatesWhenEitherButtonCompletesIt() {
        val expected = ControllerMappings.SysHotkey.FAST_FORWARD
        assertEquals(expected, ControllerMappings.matchHotkey(r1, setOf(select, r1), bindings))
        assertEquals(expected, ControllerMappings.matchHotkey(select, setOf(r1, select), bindings))
    }

    @Test fun comboWinsOverSingleOnEitherArrivingButton() {
        assertEquals(
            ControllerMappings.SysHotkey.SAVE_STATE,
            ControllerMappings.matchHotkey(r1, setOf(r1), bindings),
        )
        assertEquals(
            ControllerMappings.SysHotkey.MENU,
            ControllerMappings.matchHotkey(select, setOf(select), bindings),
        )
        assertEquals(
            ControllerMappings.SysHotkey.FAST_FORWARD,
            ControllerMappings.matchHotkey(select, setOf(r1, select), bindings),
        )
    }

    @Test fun unknownAndUnboundKeysDoNotCompleteCombo() {
        assertNull(ControllerMappings.matchHotkey(0, setOf(r1, select), bindings))
        assertNull(ControllerMappings.matchHotkey(104, setOf(r1, select), bindings))
    }

    @Test fun singleBindingStillMatchesOnReleaseWithoutHeldKeys() {
        assertEquals(
            ControllerMappings.SysHotkey.SAVE_STATE,
            ControllerMappings.matchHotkey(r1, emptySet(), bindings),
        )
    }

    @Test fun duplicateReversedBindingsKeepRuntimePriority() {
        val duplicates = listOf(
            ControllerMappings.RuntimeHotkey(ControllerMappings.SysHotkey.FAST_FORWARD, r1, select),
            ControllerMappings.RuntimeHotkey(ControllerMappings.SysHotkey.MENU, select, r1),
        )
        for (arriving in listOf(r1, select)) {
            assertEquals(
                ControllerMappings.SysHotkey.FAST_FORWARD,
                ControllerMappings.matchHotkey(arriving, setOf(r1, select), duplicates),
            )
        }
    }

    @Test fun reverseOrderHoldEndsOnEitherRelease() {
        for (released in listOf(r1, select)) {
            val hold = HotkeyHoldState()
            hold.start(mainKey = r1, modifierKey = select)
            assertFalse(hold.release(104))
            assertTrue(hold.release(released))
            assertFalse(hold.release(if (released == r1) select else r1))
        }
    }
}
