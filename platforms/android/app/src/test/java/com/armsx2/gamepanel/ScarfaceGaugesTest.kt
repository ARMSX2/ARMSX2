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
        assertTrue(gauges.tap(onFoot, 300f, 400f, false))
        assertFalse("on his values", gauges.tap(onFoot, 900f, 400f, false))
        val driving = frame(Field.Shown to 127, Field.Vehicle to 1)
        val before = GamePanel.miles
        assertTrue(gauges.tap(driving, 900f, 400f, false))
        assertEquals(!before, GamePanel.miles)
        assertTrue("on the map", gauges.tap(driving, 300f, 400f, false))
        assertEquals(!before, GamePanel.miles)
        gauges.tap(driving, 900f, 400f, false)
        assertFalse("without a map", gauges.tap(frame(Field.Shown to 6), 300f, 400f, false))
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
