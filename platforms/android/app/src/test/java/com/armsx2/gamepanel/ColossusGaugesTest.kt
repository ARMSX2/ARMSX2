// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ColossusGaugesTest {
    private val ring = ChargeRing()

    /** Strengths that rise from 100 to [until] by 100 every 100 ms, the first one at 1000 ms. Returns the time of the last. */
    private fun rise(until: Int): Long {
        var now = 900L
        ring.clear()
        ring.add(0, now)
        for (charge in 100..until step 100) {
            now += 100
            assertTrue(ring.add(charge, now))
        }
        return now
    }

    @Test fun theRingGrowsWithTheStrengthAndIsWideWhileThatRises() {
        assertFalse("nothing to draw", ring.add(0, 900))
        rise(400)
        assertEquals(400, ring.outer)
        assertEquals("it began less than half a second ago", 0, ring.inner)
        assertEquals(1f, ring.light, 0f)
        rise(900)
        assertEquals(900, ring.outer)
        assertEquals("what it was 600 ms ago, the last reading before the trail", 300, ring.inner)
    }

    @Test fun thereIsNoRingWhenTheStrengthStands() {
        val now = rise(500)
        for (t in 50L..500L step 50) assertTrue(ring.add(500, now + t))
        assertTrue(ring.outer > ring.inner)
        assertTrue("the page has to be drawn without it", ring.add(500, now + 550))
        for (t in 600L..1000L step 50) {
            assertFalse(ring.add(500, now + t))
            assertEquals(ring.outer, ring.inner)
        }
        assertTrue("it goes on", ring.add(520, now + 1050))
        assertEquals(520, ring.outer)
        assertEquals(500, ring.inner)
    }

    /** After a colossus has fallen the game leaves the strength at its most, and shows nothing. */
    @Test fun aStrengthThatWasThereBeforeShowsNothing() {
        for (t in 1000L..3000L step 50) assertFalse(ring.add(1000, t))
        assertEquals(0f, ring.halo, 0f)

        // The same behind a film, for which there are no readings.
        ring.clear()
        ring.add(0, 1000)
        for (t in 2000L..3000L step 50) assertFalse(ring.add(1000, t))
        assertFalse("nor when it goes", ring.add(0, 3050))
    }

    @Test fun theRingStaysAndFadesWhenItIsOver() {
        val now = rise(700)
        assertTrue(ring.add(0, now + 100))
        assertEquals("where it was", 700, ring.outer)
        assertEquals(1 - 100 / 533f, ring.light, .001f)
        assertTrue(ring.add(0, now + 400))
        assertEquals("its middle goes on", 500, ring.inner)
        assertEquals(1 - 400 / 533f, ring.light, .001f)
        assertTrue("the page has to be drawn without it", ring.add(0, now + 540))
        assertEquals(0, ring.outer)
        assertEquals(0, ring.inner)
        assertFalse(ring.add(0, now + 600))
    }

    @Test fun aNewStabBeginsInTheMiddleAgain() {
        val now = rise(700)
        ring.add(0, now + 50)
        ring.add(20, now + 100)
        assertEquals(20, ring.outer)
        assertEquals(0, ring.inner)
        assertEquals(1f, ring.light, 0f)
        assertEquals(0f, ring.halo, 0f)
    }

    @Test fun aLightGoesAroundTheGaugeOnceAtTheTop() {
        val now = rise(1000)
        assertEquals("it begins dark", 0f, ring.halo, .001f)
        ring.add(1000, now + 300)
        assertEquals(1f, ring.halo, .001f)
        ring.add(0, now + 450)
        assertEquals("also when he has stabbed", .707f, ring.halo, .001f)
        ring.add(0, now + 600)
        assertEquals(0f, ring.halo, 0f)

        val again = rise(1000)
        for (t in 100L..2000L step 100) {
            ring.add(1000, again + t)
            if (t >= 600) assertEquals("only once", 0f, ring.halo, 0f)
        }
        rise(900)
        assertEquals("not below it", 0f, ring.halo, 0f)
    }

    @Test fun nothingStaysAfterAnotherStateWasLoaded() {
        val gauges = ColossusGauges()
        val v = GamePanelFrame()
        for (field in listOf(Field.Health, Field.Capacity, Field.Stamina, Field.StaminaCap)) v.values[field.ordinal] = 100
        gauges.sample(v, 950)
        v.values[Field.ColossusCharge.ordinal] = 1000
        assertTrue(gauges.sample(v, 1000))
        gauges.sample(v, 1300)
        assertEquals(1000, gauges.ring.outer)
        assertEquals(1f, gauges.ring.halo, .001f)
        gauges.reset()
        v.values[Field.ColossusCharge.ordinal] = 0
        assertFalse(gauges.sample(v, 1350))
        assertEquals(0, gauges.ring.outer)
        assertEquals(0f, gauges.ring.halo, 0f)
    }

    /** How often the ground gets lightest in three seconds, read every 10 ms. */
    private fun beats(left: Int, most: Int): Int {
        val pulse = LowPulse()
        val seen = List(300) {
            pulse.pass(10, left, most)
            pulse.light
        }
        assertTrue(seen.all { it in 0f..1f })
        return (1 until 299).count { seen[it] > .9f && seen[it] > seen[it - 1] && seen[it] >= seen[it + 1] }
    }

    @Test fun theGroundPulsesFasterTheLessIsLeft() {
        assertEquals("half is enough", 0, beats(50, 100))
        assertEquals(0, beats(108, 108))
        assertEquals("just below it, once in two thirds of a second", 5, beats(49, 100))
        assertEquals("a quarter", 7, beats(27, 108))
        assertEquals("nothing left, five times in a second", 15, beats(0, 100))
    }

    @Test fun theGroundIsDarkAgainWhenThereIsEnough() {
        val gauges = ColossusGauges()
        val v = GamePanelFrame()
        fun at(now: Long, grip: Int, health: Int): Boolean {
            for ((field, value) in listOf(Field.Stamina to grip, Field.StaminaCap to 108, Field.Health to health, Field.Capacity to 104))
                v.values[field.ordinal] = value
            return gauges.sample(v, now)
        }
        assertFalse("nothing to draw again", at(1000, 108, 104))
        assertTrue(at(1050, 30, 104))
        assertTrue(at(1100, 30, 104))
        assertTrue(gauges.gripPulse.light > .5f)
        assertEquals("each for itself", 0f, gauges.healthPulse.light, 0f)
        assertTrue(at(1150, 90, 20))
        assertEquals(0f, gauges.gripPulse.light, 0f)
        assertTrue(gauges.healthPulse.light > .5f)
        gauges.reset()
        assertEquals(0f, gauges.healthPulse.light, 0f)
        assertFalse(at(9000, 108, 104))
    }

    @Test fun thePageCanDrawEveryStrength() {
        for (height in listOf(896f, 1049f)) for (charge in listOf(1, 20, 60, 500, 999, 1000)) {
            val gauges = ColossusGauges()
            val v = GamePanelFrame()
            gauges.sample(v, 950)
            v.values[Field.ColossusCharge.ordinal] = charge
            v.values[Field.ColossusStab.ordinal] = charge
            v.values[Field.ColossusFlash.ordinal] = 1000 - charge
            for (now in 1000L..2000L step 100) {
                gauges.sample(v, now)
                NotingPen(height).page(gauges, v)
            }
        }
    }
}
