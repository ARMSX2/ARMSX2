// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Test

class PadOutputsTest {
    private val events = mutableListOf<List<Int>>()
    private var pressure = 0
    private val pad = PadOutputs({ pressure }) { port, code, range, down ->
        events.add(listOf(port, code, if (down) range else -1))
    }

    @Test fun crossAndComboReleaseInEitherOrder() {
        for (first in listOf("touch", "combo")) {
            events.clear()
            pad.set("touch", 0, 96, true)
            pad.set("combo", 0, 96, true)
            pad.set("combo", 0, 97, true)
            pad.set(first, 0, 96, false)
            assertEquals(listOf(listOf(0, 96, 32767), listOf(0, 97, 32767)), events)
            pad.set(if (first == "touch") "combo" else "touch", 0, 96, false)
            pad.set("combo", 0, 97, false)
            assertEquals(listOf(listOf(0, 96, -1), listOf(0, 97, -1)), events.takeLast(2))
        }
    }

    @Test fun disconnectRestoresPressureReleasesStickAndIgnoresLateUp() {
        pad.set("touch", 0, 96, true)
        pressure = 5000
        pad.refresh()
        pad.set("pad7:key", 0, 96, true, 22000)
        pad.set("pad7:motion", 0, 111, true, 18000)
        pad.set("pad70:key", 1, 96, true)
        events.clear()
        pad.release("pad7:")
        pad.set("pad7:key", 0, 96, false)
        assertEquals(listOf(listOf(0, 96, 5000), listOf(0, 111, -1)), events)
        events.clear()
        pad.clear()
        pad.refresh()
        assertEquals(0, events.size)
    }

    @Test fun turboRevealsHeldMacroAndShortTapKeepsBothEdges() {
        pad.set("macro", 0, 96, true, 8000)
        repeat(2) {
            pad.set("turbo", 0, 96, true)
            pad.set("turbo", 0, 96, false)
        }
        pad.set("macro", 0, 96, false)
        pad.set("touch", 0, 96, true)
        pad.set("touch", 0, 96, false)
        assertEquals(listOf(8000, 32767, 8000, 32767, 8000, -1, 32767, -1), events.map { it.last() })
    }

    @Test fun unplugRestoresHeldButtonOnlyWhenLastModifierIsGone() {
        val buttons = PadOutputs({ pressure }, { pressure = if (it) 10000 else 0 }) { _, _, value, _ ->
            events.add(listOf(value))
        }
        buttons.set("touch", 0, 96, true)
        buttons.modifier("pad7:trigger", true)
        buttons.modifier("touchHalf", true)
        buttons.modifier("touchHalf", false)
        assertEquals(listOf(32767, 10000), events.flatten())
        buttons.release("pad7:")
        assertEquals(listOf(32767, 10000, 32767), events.flatten())
    }

    @Test fun bootHoldReleasedBeforePhysicalPressEmitsFreshEdge() {
        // The boot hold presses Cross at full value under its own owner. Releasing that owner before
        // a physical press lets the press emit a new down edge instead of merging into the held value.
        pad.set("boot", 0, 96, true, 0, force = true)
        events.clear()
        pad.release("boot")
        pad.set("pad1:key", 0, 96, true)
        assertEquals(listOf(listOf(0, 96, -1), listOf(0, 96, 32767)), events)
    }

    @Test fun triggerTravelCannotHoldThroughTurboOffOrUndoLatch() {
        for (turbo in listOf(false, true)) {
            for (axisFirst in listOf(true, false)) {
                val buttons = HotkeyButtons()
                val owns = buttons.triggerEdge(104, axis = axisFirst, down = true)
                val duplicate = buttons.triggerEdge(104, axis = !axisFirst, down = true)
                val edges = mutableListOf<String>()
                fun axis(edge: Boolean) {
                    pad.routeTrigger(turbo, !turbo, edge, { edges += "edge" }, { edges += "travel" })
                }
                if (axisFirst) axis(owns) else if (owns) edges += "edge"
                if (!axisFirst) axis(duplicate) else if (duplicate) edges += "edge"
                axis(false)
                assertEquals(listOf("edge"), edges)
            }
        }
    }
}
