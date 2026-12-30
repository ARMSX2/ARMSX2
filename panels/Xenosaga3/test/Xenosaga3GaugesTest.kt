// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class Xenosaga3GaugesTest : FrameValues {
    @Test fun battleShowsTurnsAndBothBoostStocks() {
        val pen = NotingPen(896f)
        pen.page(Xenosaga3Gauges(), Xenosaga3Frames.battle())
        assertTrue(pen.has("ACT") && pen.has("M"))
        assertEquals(2, pen.texts.count { it.text == "B" })
        assertEquals(3, pen.texts.count { it.text == "BL" })
        assertTrue(pen.has("1/3") && pen.has("2/3"))
        assertTrue(pen.has("Special Attack"))
        assertFalse(pen.has("RESERVE"))
    }

    @Test fun targetShowsGaugeFillsWithoutNumbers() {
        val pen = NotingPen(800f)
        pen.page(Xenosaga3Gauges(), Xenosaga3Frames.target())
        assertTrue(pen.has("Soldier A") && pen.has("BREAK"))
        assertFalse(pen.has("166") || pen.has("602"))
        assertTrue(pen.has("Healing Spell") && pen.has("Special Attack"))
    }

    @Test fun onlyLearnedActionsAppear() {
        val pen = NotingPen(896f)
        val party = Xenosaga3Frames.party(6).put(50, "Healing").put(55, "Attack")
        pen.page(Xenosaga3Gauges(), party)
        assertFalse(pen.has("Healing") || pen.has("Attack"))
        party.put(60, 0x204)
        pen.page(Xenosaga3Gauges(), party)
        assertTrue(pen.has("Healing") && pen.has("4"))
        assertTrue(pen.has("Attack") && pen.has("BOOST") && pen.has("2"))
    }

    @Test fun soloShowsTheLeaderAndBothMetersWithoutReserves() {
        val pen = NotingPen(1049f)
        pen.page(Xenosaga3Gauges(), Xenosaga3Frames.party(1))
        assertTrue(pen.has("ATTACKER") && pen.has("L"))
        assertTrue(pen.has("HP") && pen.has("EP"))
        assertTrue(pen.has("9999") && pen.has("/ 9999"))
        assertFalse(pen.has("RESERVE"))
    }

    @Test fun rowsKeepTheirNamesAndTheLeaderMovesIndependently() {
        val pen = NotingPen(896f)
        val party = Xenosaga3Frames.party(6)
        val data = Xenosaga3Frame(party)
        assertEquals(124, data.health(2))
        assertEquals(9999, data.maxHealth(2))
        assertEquals(1000, data.progress(2))
        assertEquals(3, data.portrait(2))
        assertEquals('B'.code, data.letter(1, 7))
        pen.page(Xenosaga3Gauges(), party)
        assertEquals(6, pen.texts.count { it.text == "LV" })
        assertTrue(pen.has("0") && pen.has("124"))
        fun y(s: String) = pen.texts.single { it.text == s }.y
        assertTrue(y("L") > y("Member B") && y("L") < y("RESERVE"))
        assertTrue(y("RESERVE") < y("Member D"))
    }

    @Test fun healthChangesToYellowAtOneQuarterAndRedAtZero() {
        val page = Xenosaga3Gauges()
        assertEquals(0xfff4f6ff.toInt(), page.healthColor(306, 1220))
        assertEquals(0xffffdd54.toInt(), page.healthColor(305, 1220))
        assertEquals(0xffffdd54.toInt(), page.healthColor(1, 1220))
        assertEquals(0xffc0384d.toInt(), page.healthColor(0, 1220))
    }
}
