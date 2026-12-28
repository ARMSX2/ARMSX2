// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.DriverGauges.Companion.LETTERS
import com.armsx2.gamepanel.DriverGauges.Companion.WEAPONS
import com.armsx2.gamepanel.DriverGauges.Companion.WEAPON_HEIGHT
import com.armsx2.gamepanel.DriverGauges.Companion.WEAPON_PICTURE
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DriverGaugesTest {
    private val gauges = PanelGame.Driver3.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private fun onFoot(vararg values: Pair<Field, Int>) = frame(
        Field.Health to 750, Field.Capacity to 1000, Field.Condition to 1000, Field.Shown to 23, Field.Scene to 1, Field.Held to 1, Field.Clip to 17,
        Field.Reserve to -1, *values,
    )

    private fun GamePanelFrame.put(at: Int, text: String) = also {
        for ((i, letter) in text.withIndex()) it.values[Field.Points.ordinal + at + i / 4] = it.values[Field.Points.ordinal + at + i / 4] or (letter.code shl i % 4 * 8)
    }

    private fun texts(v: GamePanelFrame, pictures: Pictures = Pictures(emptyMap(), hasStreets = true)): List<String> {
        val pen = NotingPen(896f, pictures)
        pen.page(gauges, v)
        return pen.texts.map { it.text }
    }

    @Test fun aTapOnTheMapShowsWhatIsNear() {
        assertTrue(gauges.tapped(onFoot(), 300f, 400f))
        assertTrue("and back", gauges.tapped(onFoot(), 300f, 400f))
        assertFalse("on his values", gauges.tapped(onFoot(), 1000f, 400f))
        assertFalse("without a map", gauges.tapped(onFoot(Field.Shown to 7, Field.Scene to 0), 300f, 400f))
        assertFalse("a city that there is not", gauges.tapped(onFoot(Field.Scene to 4), 300f, 400f))
    }

    /** With a police car to the north-east of him, which looks to the west. */
    private fun turned(turned: Int, facing: Int = 70, signs: Map<String, FloatArray> = emptyMap()): NotingPen {
        val v = onFoot(Field.East to 5000, Field.North to -3000, Field.Facing to facing, Field.Turned to turned, Field.Nearby to 1)
        v.values[Field.Points.ordinal] = (6000 shl 16) or (-2500 and 0xffff)
        v.values[Field.Points.ordinal + 1] = (1 shl 16) or 270
        gauges.sample(v, 0)
        return NotingPen(896f, Pictures(emptyMap(), known = signs)).also { it.page(gauges, v) }
    }

    @Test fun whatIsNearTurnsWithHimAndTheCityStandsStill() {
        val signs = mapOf("signs" to floatArrayOf(1f, 4000f, -3500f, 0f, 0f, 0f, 0f, 0f, 0f))
        assertEquals("the streets, the names on them, the police car and he", listOf(0f, 0f, 270f, 70f), turned(-300, signs = signs).turns)
        assertEquals(turned(0).shapes.toString(), turned(-900).shapes.toString())
        assertFalse(turned(0).has("N"))
        assertTrue(gauges.tapped(onFoot(), 300f, 400f))
        assertEquals(listOf(-70f, -70f, 200f, 0f), turned(-700, signs = signs).turns)
        assertEquals("the police car and the place to save at", 3, movedAroundTheMiddle { turned(it, signs = signs) })
    }

    @Test fun aMarkThatIsGoneForOneReadingStays() {
        fun reading(vararg marks: Int): List<Int> {
            val v = onFoot(Field.Nearby to marks.size)
            for ((i, mark) in marks.withIndex()) v.values[Field.Points.ordinal + i * 2] = mark
            v.values[Field.Points.ordinal + 32] = 7 // what is behind the marks
            gauges.sample(v, 0)
            assertEquals(7, v.values[Field.Points.ordinal + 32])
            return List(v[Field.Nearby]) { v.values[Field.Points.ordinal + it * 2] }
        }
        assertEquals(listOf(10, 20), reading(10, 20))
        assertEquals("none", listOf(10, 20), reading())
        assertEquals(listOf(11, 21), reading(11, 21))
        assertEquals("not all", listOf(11, 21), reading(12))
        assertEquals("and for good", listOf(12), reading(12))
        assertEquals("one more", listOf(12, 22), reading(12, 22))
        gauges.reset()
        assertEquals("another state", emptyList<Int>(), reading())
    }

    @Test fun theGameKeepsItsMapUntilThePanelHasOne() {
        val rest = setOf(Item.Health, Item.Heat, Item.Energy, Item.Weapon, Item.Speed, Item.Clock, Item.Foe)
        assertEquals(rest, gauges.draws(Pictures(emptyMap(), hasStreets = false)))
        assertEquals(rest + Item.Map, gauges.draws(Pictures(emptyMap(), hasStreets = true)))
    }

    @Test fun whatBelongsToNoCityStays() {
        for (name in listOf("title", "letters", "health", "felony", "damage", "weapon6", "weapon14")) assertTrue(name, gauges.stays(name))
        for (name in listOf("map", "land", "names", "signs", "goal", "safehouse", "police", "chaser")) assertFalse(name, gauges.stays(name))
    }

    @Test fun itWritesTheRoundsAsTheGameDoes() {
        assertTrue("17/-" in texts(onFoot()))
        assertTrue("6/24" in texts(onFoot(Field.Held to 9, Field.Clip to 6, Field.Reserve to 24)))
        assertTrue("nothing in his hands", texts(onFoot(Field.Held to 0)).none { '/' in it })
    }

    @Test fun theSpeedHasTheUnitOfTheGame() {
        val miles = texts(onFoot(Field.Vehicle to 1, Field.Speed to 87, Field.Miles to 1))
        assertTrue("$miles", "87" in miles && "MPH" in miles && "17/-" in miles)
        val kilometres = texts(onFoot(Field.Vehicle to 1, Field.Speed to 140))
        assertTrue("$kilometres", "140" in kilometres && "KPH" in kilometres)
        assertTrue("on foot", texts(onFoot()).none { it == "MPH" || it == "KPH" })
    }

    @Test fun theClockShowsOnlyWhereTheGameHasOne() {
        assertTrue("01:23.45" in texts(onFoot(Field.Shown to 31, Field.TimeLeft to 8345)))
        assertTrue(texts(onFoot(Field.TimeLeft to 8345)).none { ':' in it })
        assertEquals("-00:09.05", DriverGauges.time(-905))
        assertEquals("99:59.99", DriverGauges.time(599999))
    }

    @Test fun aGameWithoutHisHealthHasNoBarForIt() {
        assertTrue(texts(onFoot()).containsAll(listOf("HEALTH", "FELONY", "DAMAGE")))
        val quick = texts(onFoot(Field.Shown to DriverGauges.DAMAGE))
        assertTrue("$quick", "DAMAGE" in quick && "HEALTH" !in quick && "FELONY" !in quick)
    }

    @Test fun eachGaugeOfAMissionHasItsName() {
        val v = onFoot(Field.DriverMeters to 2, Field.DriverFirst to 0x103e8, Field.DriverSecond to 0x10064)
        v.put(52, "Somebody").put(58, "Somebody else")
        val both = texts(v)
        assertTrue("$both", "Somebody" in both && "Somebody else" in both)
        v.values[Field.DriverMeters.ordinal] = 1
        assertFalse("Somebody else" in texts(v))
        v.values[Field.DriverMeters.ordinal] = 0
        assertFalse("Somebody" in texts(v))
    }

    @Test fun theBarsGoFromGreenToRed() {
        assertEquals(DriverGauges.GREEN, DriverGauges.between(DriverGauges.GREEN, DriverGauges.RED, 0f))
        assertEquals(DriverGauges.RED, DriverGauges.between(DriverGauges.GREEN, DriverGauges.RED, 1.2f))
        assertEquals(0xff808080.toInt(), DriverGauges.between(0xff000000.toInt(), 0xffffffff.toInt(), .505f))
    }

    @Test fun everyWeaponHasAPictureAndAName() {
        assertEquals((6..14).toSet(), WEAPON_PICTURE.drop(1).toSet())
        assertEquals(WEAPONS.size, WEAPON_HEIGHT.size)
        for (name in WEAPONS) assertTrue(name, name.all { it == ' ' || it in LETTERS.characters })
        assertEquals(LETTERS.columns, LETTERS.characters.length)
    }

    @Test fun aNameMovesALittleWhereItWouldMeetAnother() {
        // Two at the same place, one next to them and the mark of a place to save at.
        val signs = listOf(
            listOf(0f, 0f, 0f, 5000f, 800f, 0f, 0f, 100f, 16f), listOf(0f, 0f, 0f, 5000f, 800f, 0f, 16f, 100f, 32f),
            listOf(0f, 0f, 0f, 5000f, 800f, 0f, 32f, 100f, 48f), listOf(0f, 0f, 0f, 5000f, 800f, 0f, 48f, 100f, 64f),
        ).flatten().toFloatArray()
        val taken = DriverGauges.places(signs, 400f, 400f, .0146f, 0f, 810f)
        assertEquals("the last one finds no place", 3, taken.size)
        for ((i, a) in taken.withIndex()) for (b in taken.drop(i + 1)) assertTrue("$i", a.bottom <= b.top || b.bottom <= a.top)
        val near = DriverGauges.places(floatArrayOf(0f, 27000f, 0f, 5000f, 800f, 0f, 0f, 100f, 16f), 400f, 400f, .0146f, 0f, 810f).single()
        assertTrue("it stays on the map", near.right <= 810f)
        assertTrue("beyond the map", DriverGauges.places(floatArrayOf(0f, 60000f, 0f, 5000f, 800f, 0f, 0f, 100f, 16f), 400f, 400f, .0146f, 0f, 810f).isEmpty())
    }
}
