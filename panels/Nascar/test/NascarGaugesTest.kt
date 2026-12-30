// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class NascarGaugesTest {
    @Test fun theStartAndATimedLapOnBothScreens() = inOtherLanguages {
        val gauges = NascarGauges()
        val v = GamePanelFrame()
        v.values[Field.Rank.ordinal] = 23
        v.values[Field.Laps.ordinal] = 200
        v.values[Field.Speed.ordinal] = 154
        v.values[Field.Revs.ordinal] = 8012
        for (height in listOf(896f, 1049f)) {
            val pen = NotingPen(height)
            v.values[Field.Gear.ordinal] = -1
            v.values[Field.Lap.ordinal] = 0
            for (field in listOf(Field.LapTime, Field.LastLap, Field.BestLap)) v.values[field.ordinal] = RaceText.NO_TIME
            pen.page(gauges, v)
            assertTrue(pen.has("N") && pen.has("0/200"))
            assertEquals(3, pen.texts.count { it.text == "--:--.---" })

            v.values[Field.Gear.ordinal] = 0
            v.values[Field.Lap.ordinal] = 113
            v.values[Field.LapTime.ordinal] = 7004
            v.values[Field.LastLap.ordinal] = 62017
            v.values[Field.BestLap.ordinal] = 54987
            pen.page(gauges, v)
            for (value in listOf("23", "113/200", "154", "8012", "R", "7.004", "1:02.017", "54.987"))
                assertTrue(value, pen.has(value))
        }
    }
}
