// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.ScarfaceGauges.Companion.LETTERS
import com.armsx2.gamepanel.ScarfaceGauges.Companion.WEAPONS
import com.armsx2.gamepanel.ScarfaceGauges.Companion.WEAPON_PICTURE
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ScarfaceGaugesTest {
    private val gauges = PanelGame.Scarface.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun aTapZoomsTheMapAndChangesTheUnitOfTheSpeed() {
        val onFoot = frame(Field.Shown to 127)
        assertTrue(gauges.tapped(onFoot, 300f, 400f))
        assertFalse("on his values", gauges.tapped(onFoot, 900f, 400f))
        val driving = frame(Field.Shown to 127, Field.Vehicle to 1)
        val before = GamePanel.miles
        assertTrue(gauges.tapped(driving, 900f, 400f))
        assertEquals(!before, GamePanel.miles)
        assertTrue("on the map", gauges.tapped(driving, 300f, 400f))
        assertEquals(!before, GamePanel.miles)
        gauges.tapped(driving, 900f, 400f)
        assertFalse("without a map", gauges.tapped(frame(Field.Shown to 6), 300f, 400f))
    }

    @Test fun theLastFloorStaysUntilTheNextIsThere() {
        assertTrue(gauges.beside(144, 146))
        assertFalse("another building", gauges.beside(144, 152))
        assertFalse("the street outside", gauges.beside(144, 1))
        assertFalse("the city and the islands", gauges.beside(1, 2))
        assertFalse("no map", gauges.beside(0, 1))
    }

    @Test fun theGameKeepsItsMapUntilThePanelHasOne() {
        assertEquals(setOf(Item.Health, Item.Rage, Item.Weapon, Item.Money, Item.Heat), gauges.draws(Pictures(emptyMap(), hasStreets = false)))
        assertTrue(Item.Map in gauges.draws(Pictures(emptyMap(), hasStreets = true)))
    }

    @Test fun everyWeaponHasAPictureAndANameThatTheLettersCanWrite() {
        for (weapon in 1..26) {
            val picture = WEAPON_PICTURE[weapon]
            assertTrue("$weapon", picture in 1..weapon)
            assertTrue("$weapon", WEAPONS.getValue(picture).all { it == ' ' || it in LETTERS.characters })
        }
        assertEquals(LETTERS.columns, LETTERS.characters.length)
    }

    @Test fun theCirclesAreAtTheEndOfTheFrameAndTheMarksSayTheirLevel() {
        val v = frame(Field.Circles to 2, Field.Nearby to 3)
        val points = Field.Points.ordinal
        v.values[points + 62] = (-300 shl 16) or (200 and 0xffff)
        v.values[points + 63] = 3608
        v.values[points + 61] = 750
        val first = ScarfaceGauges.Companion.Circle(v, 0)
        assertEquals(listOf(-300, 200, 3608), listOf(first.east, first.north, first.radius))
        assertEquals(750, ScarfaceGauges.Companion.Circle(v, 1).radius)
        for ((i, look) in listOf(0x10f, 0x20f, 15).withIndex()) v.values[points + i * 2 + 1] = look
        assertEquals(listOf(1, -1, 0), (0..2).map { ScarfaceGauges.level(Marker(v, it)) })
        assertEquals(15, Marker(v, 0).icon)
    }

    /** The length on the page's scale, which says how far the map reaches. */
    private fun scale(v: GamePanelFrame): String {
        val pen = NotingPen(896f)
        pen.page(gauges, v)
        return pen.texts.single { it.text.endsWith(" m") }.text
    }

    @Test fun theMapReachesFartherWhileThePoliceLookForHimInAnArea() {
        fun searched(radius: Int, scene: Int = 1) = frame(Field.Shown to 127, Field.Scene to scene, Field.Circles to 1)
            .also { it.values[Field.Points.ordinal + 63] = radius }
        val calm = frame(Field.Shown to 127, Field.Scene to 1)
        assertFalse(gauges.sample(calm, 0))
        assertEquals("71 m", scale(calm))
        assertFalse("the circle around a policeman", gauges.sample(searched(750), 0))
        assertFalse("on a floor", gauges.sample(searched(3608, 144), 0))

        assertTrue(gauges.sample(searched(3608), 0))
        assertFalse("only once", gauges.sample(searched(3608), 250))
        assertEquals("166 m", scale(searched(3608)))
        assertTrue("and back", gauges.sample(calm, 500))
        assertEquals("71 m", scale(calm))

        while (scale(calm) != "166 m") gauges.tapped(calm, 300f, 400f)
        gauges.tapped(calm, 300f, 400f)
        val chosen = scale(calm)
        gauges.sample(searched(3608), 1000)
        gauges.sample(calm, 1250)
        assertEquals("what he had chosen himself", chosen, scale(calm))
    }

    // ---- The map turns ----

    private val map = TurningMap(0, 324f) { ScarfaceGauges() }

    /** He is 100 metres east and 200 north of the middle of the map, and there may be a mark so many decimetres from him. */
    private fun turned(tenths: Int, mark: Pair<Int, Int>? = null) =
        frame(Field.Shown to 1, Field.East to 1000, Field.North to 2000, Field.Turned to tenths, Field.Nearby to if (mark == null) 0 else 1).also {
            if (mark == null) return@also
            it.values[Field.Points.ordinal] = (1000 + mark.first) shl 16 or (2000 + mark.second and 0xffff)
            it.values[Field.Points.ordinal + 1] = 15
        }

    @Test fun northGoesAroundTheMapAsItTurns() = map.northGoesAround(301f) { turned(it) }

    @Test fun theStreetsAndHisArrowTurnWithTheMap() =
        map.streetsAndArrowTurn { tenths, facing -> turned(tenths).also { it.values[Field.Facing.ordinal] = facing } }

    @Test fun aMarkIsWhereTheGamesMapHasIt() {
        fun mark(tenths: Int, east: Int, north: Int) = map.marker(turned(tenths), turned(tenths, east to north))
        // 296 units are 300 metres.
        assertWay("in the east, north up", 98.7f, 0f, mark(0, 1000, 0))
        assertWay("in the east, looking east", 0f, -98.7f, mark(-900, 1000, 0))
        assertWay("in the north, looking east", -98.7f, 0f, mark(-900, 0, 1000))
        assertWay("in the south-west, looking south", 49.3f, -98.7f, mark(1800, -500, -1000))
        assertWay("on the rim, 30 degrees above the right", 256.3f, -148f, mark(-300, 20000, 0))
    }

    @Test fun anAreaOfThePoliceTurnsWithTheMap() {
        fun area(tenths: Int) = turned(tenths).also {
            it.values[Field.Circles.ordinal] = 1
            it.values[Field.Points.ordinal + 62] = 2000 shl 16 or 2000
            it.values[Field.Points.ordinal + 63] = 500
        }
        assertWay("in the east, north up", 98.7f, 0f, map.marker(turned(0), area(0)))
        assertWay("in the east, looking east", 0f, -98.7f, map.marker(turned(-900), area(-900)))
    }

    @Test fun aLittleOfHisHealthIsNotNone() {
        assertEquals(0, ScarfaceGauges.percent(0, 800))
        assertEquals(1, ScarfaceGauges.percent(3, 800))
        assertEquals(99, ScarfaceGauges.percent(799, 800))
        assertEquals(100, ScarfaceGauges.percent(800, 800))
    }

    @Test fun onlyTheTitleIsMadeBrighter() {
        val title = intArrayOf(0x80401010.toInt(), 0xffa6a8aa.toInt())
        gauges.recolour("title", title)
        assertEquals(0x80a02828.toInt(), title[0])
        assertEquals(-1, title[1])
        val icon = intArrayOf(0xff401010.toInt())
        gauges.recolour("icon5", icon)
        assertEquals(0xff401010.toInt(), icon[0])
    }
}
