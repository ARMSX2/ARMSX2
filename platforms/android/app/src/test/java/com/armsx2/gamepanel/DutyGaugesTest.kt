// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DutyGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Radar to 1, Field.Clip to 7, Field.Reserve to 112, Field.Magazine to 8, Field.Grenades to 4, Field.Special to 6, Field.Pose to 1, *values,
        )) v.values[field.ordinal] = value
    }

    private fun lines(vararg texts: String): Bitmap {
        val pixels = texts.flatMap { text ->
            List(24) { i -> (0 until 4).sumOf { (text.getOrNull(i * 4 + it)?.code ?: 0) shl it * 8 } }.flatMap { listOf(0xff shl 24 or (it ushr 16), 0xff shl 24 or (it and 0xffff)) }
        }
        return Bitmap.createBitmap(pixels.toIntArray(), 48, texts.size, Bitmap.Config.ARGB_8888)
    }

    private fun pictures(vararg goals: String, other: String = "Thompson") = Pictures(
        mapOf("dial" to Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888), "lines" to lines("M1 Garand", other, *goals)),
    )

    private fun drawn(v: GamePanelFrame, pictures: Pictures, gauges: DutyGauges = DutyGauges()) = NotingPen(896f, pictures).also { it.page(gauges, v) }

    @Test fun theWeaponIsThereWithItsRounds() {
        val pen = drawn(frame(), pictures("Take the Church."))
        for (text in listOf("M1 Garand", "Thompson", "7", "112", "x4", "x6", "Mission Objectives", "Take the Church.")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("0/1"))
    }

    @Test fun whatTheGameDoesNotShowIsNotThere() {
        val pen = drawn(frame(Field.Clip to -1, Field.Grenades to -1, Field.Special to -1), pictures(other = ""))
        assertTrue("one that is loaded round by round", pen.has("112"))
        assertFalse(pen.has("-1") || pen.has("x-1") || pen.has("Thompson"))
        val none = NotingPen(896f, Pictures(emptyMap()))
        none.page(DutyGauges(), frame(Field.Clip to -1, Field.Reserve to -1, Field.Grenades to -1, Field.Special to -1, Field.Radar to 0))
        assertEquals(listOf("Mission Objectives"), none.texts.map { it.text }.distinct())
    }

    @Test fun theGoalsHaveTheCompassPlaceWhenThereIsNone() {
        val goal = "Get a Thompson from the supply crate."
        assertFalse("too long for the place beside the compass", drawn(frame(), pictures(goal)).has(goal))
        for (v in listOf(frame(Field.Radar to 0), frame(Field.Radar to 0, Field.Vehicle to 1, Field.Clip to -1, Field.Reserve to -1, Field.Grenades to -1))) {
            val pen = drawn(v, pictures(goal))
            assertTrue("in one line", pen.has(goal))
        }
        assertTrue(drawn(frame(Field.Radar to 0), pictures(goal)).has("112"))
    }

    @Test fun aTapBringsTheMapNearer() {
        val gauges = DutyGauges()
        val v = frame(Field.Radar to 2, Field.Scene to 32767, Field.East to 44237, Field.North to 43582, Field.Facing to 452)
        val pictures = pictures("Meet Ingram.")
        val place = drawn(v, pictures, gauges).places.single()
        assertTrue(place.right - place.left >= 600f)
        assertEquals(place.right - place.left, place.bottom - place.top, .1f)
        val far = drawn(v, pictures, gauges)
        assertTrue(far.tap(100f, (place.top + place.bottom) / 2, false))
        val near = drawn(v, pictures, gauges)
        assertTrue("the rest of the page stays", near.has("112") && near.has("Meet Ingram."))
        fun widest(pen: NotingPen) = pen.shapes.filter { it.right <= place.right + 1f }.maxOf { it.right - it.left }
        assertTrue("the circle has all the room", widest(near) > place.right - place.left - 40f)
        assertEquals(1, near.places.size)
        assertTrue("the compass needs no tap", drawn(frame(), pictures, DutyGauges()).places.isEmpty())
    }

    @Test fun aTankHasNoWeaponOfHis() {
        val pen = drawn(frame(Field.Vehicle to 1, Field.Condition to 500, Field.Pose to 0, Field.Clip to -1, Field.Reserve to -1, Field.Grenades to -1), pictures("Go on."))
        assertTrue(pen.has("Go on."))
        assertFalse(pen.has("M1 Garand"))
    }

    @Test fun onASeatTheWeaponHasOnlyItsName() {
        val pictures = pictures(*Array(8) { "Goal number $it" }, other = "")
        val v = frame(Field.Pose to 0, Field.Clip to -1, Field.Reserve to -1, Field.Grenades to -1, Field.Special to -1)
        val pen = drawn(v, pictures)
        assertTrue(pen.has("M1 Garand"))
        for (i in 0 until 8) assertTrue("the goals have the rest", pen.has("Goal number $i"))
        assertTrue(drawn(v.also { it.values[Field.Radar.ordinal] = 0 }, pictures).has("M1 Garand"))
    }

    @Test fun longGoalsTakeSeveralLines() {
        val pen = drawn(frame(), pictures("Get a Thompson sub-machine gun from the supply crate."))
        assertFalse(pen.has("Get a Thompson sub-machine gun from the supply crate."))
        assertTrue(pen.texts.any { it.text.startsWith("Get a Thompson") })
        assertTrue(pen.texts.any { it.text.endsWith("supply crate.") })
    }

    @Test fun whatIsDoneWaitsForATap() {
        val names = List(12) { "Goal number $it" }
        val pictures = pictures(*names.toTypedArray())
        val gauges = DutyGauges()
        val v = frame(Field.PrimaryDone to 0x5aaaaa)
        val pen = drawn(v, pictures, gauges)
        assertTrue(pen.has("Goal number 11") && pen.has("Goal number 10") && pen.has("10/12"))
        assertFalse(pen.has("Goal number 0"))
        assertTrue(pen.tapOn("Goal number 11"))
        val list = drawn(v, pictures, gauges)
        for (name in names) assertTrue(name, list.has(name))
        assertFalse("the list has the weapon's room", list.has("112"))
        assertTrue(list.tapOn("Goal number 0"))
        assertFalse(drawn(v, pictures, gauges).has("Goal number 0"))
        assertTrue("a few need no list", drawn(v, pictures("One", "Two"), DutyGauges()).places.isEmpty())
    }

    @Test fun theGameKeepsItsCompassUntilTheDialIsThere() {
        val gauges = DutyGauges()
        assertFalse(Item.Compass in gauges.draws(Pictures(emptyMap())))
        assertTrue(Item.Compass in gauges.draws(pictures()))
        assertFalse(Item.Map in gauges.draws(pictures()))
        assertTrue(Item.Map in gauges.draws(Pictures(mapOf("map" to Bitmap.createBitmap(256, 256, Bitmap.Config.ARGB_8888)))))
        assertEquals("the map of a mission comes with it", 8, gauges.ofScene)
        assertTrue(gauges.stays("dial") && !gauges.stays("map"))
        assertTrue(Item.Weapon in gauges.draws(Pictures(emptyMap())))
        assertEquals(4, gauges.changing)
        assertEquals(77, gauges.painted(frame(Field.Goals to 77)))
    }
}
