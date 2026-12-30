// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.DragonQuestGauges.Companion.position
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DragonQuestGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().apply { for ((field, value) in values) this.values[field.ordinal] = value }

    private fun GamePanelFrame.put(at: Int, text: String) = text.forEachIndexed { i, ch ->
        val value = Field.Points.ordinal + at + i / 4
        values[value] = values[value] or (ch.code shl i % 4 * 8)
    }

    @Test fun oneOfThePartyIsReadBackFromItsValues() {
        val v = frame(Field.Members to 2)
        v.put(7, "Longest name")
        v.values[Field.Points.ordinal + 10] = (7 shl 16) or 999
        v.values[Field.Points.ordinal + 11] = (0 shl 16) or 40
        v.values[Field.Points.ordinal + 12] = 1828
        v.values[Field.Points.ordinal + 13] = 99 or (3 shl 8) or (0b10010010 shl 16)
        val member = Member(v, 1)
        assertEquals("Longest name", member.name)
        assertEquals(listOf(7, 999, 0, 40), listOf(member.health, member.mostHealth, member.magic, member.mostMagic))
        assertEquals(listOf(1828, 99, 50), listOf(member.toNext, member.level, member.tension))
        assertEquals(listOf(Ailment.Asleep, Ailment.Poisoned, Ailment.Cursed), member.ailments)
        assertEquals("", Member(v, 0).name)
    }

    @Test fun theSquaresOfTheWorldLieSideBySide() {
        fun corner(row: Int, column: Int) = (3 shl 24) or (row shl 4) or column
        val gauges = DragonQuestGauges()
        for ((row, column) in listOf(2 to 4, 2 to 6, 1 to 5, 3 to 5, 3 to 6, 1 to 4))
            assertTrue("$row $column", gauges.beside(corner(2, 5), corner(row, column)))
        for ((row, column) in listOf(2 to 3, 2 to 7, 0 to 5, 4 to 5))
            assertFalse("$row $column", gauges.beside(corner(2, 5), corner(row, column)))
        assertFalse("a town", gauges.beside(corner(2, 5), (1 shl 24) or (2 shl 4) or 5))
        assertFalse("two towns", gauges.beside((1 shl 24) or 1, (1 shl 24) or 2))
        assertFalse("no map", gauges.beside(0, corner(0, 0)))
        assertEquals(listOf(Field.Scene), gauges.ofMap)
    }

    @Test fun anEnemyIsReadBackFromItsValues() {
        val v = frame(Field.Foes to 4)
        v.put(28 + 21, "Lord of the Dragovians")
        v.values[Field.Points.ordinal + 28 + 27] = 3
        assertEquals("Lord of the Dragovians", FoeKind(v, 3).name)
        assertEquals(3, FoeKind(v, 3).count)
    }

    /** From above: half a pixel to a unit across, a quarter down, around the middle. */
    private fun flat(low: Float, high: Float) =
        floatArrayOf(0f, 100f, 0f, -50f, .5f, 0f, 0f, 0f, 0f, .25f, 0f, 0f, 0f, 1f, 256f, 224f, -900f, low, -900f, 900f, high, 900f)

    private fun at(x: Int, height: Int, z: Int, facing: Int, room: Int = 5) =
        frame(Field.East to x * 10, Field.Height to height * 10, Field.North to -z * 10, Field.Facing to facing, Field.Room to room)

    @Test fun heIsOnTheFloorThatHasHisHeight() {
        val floors = flat(0f, 60f) + flat(60f, 120f)
        val (spot, faces) = position(at(120, 70, 50, 90), floors, FloatArray(0))
        assertEquals(1, spot!!.floor)
        assertEquals(266f, spot.x, .01f)
        assertEquals(249f, spot.y, .01f)
        assertEquals(90f, faces!!, .01f)
        assertEquals(0, position(at(120, 10, 50, 0), floors, FloatArray(0)).first!!.floor)
        assertNull("between the floors he is on none", position(at(120, 130, 50, 0), floors, FloatArray(0)).first)
    }

    @Test fun hisDirectionFollowsTheMapsScale() {
        // South-east in the game is flatter where the map is half as high as it is wide.
        val faces = position(at(0, 0, 0, 135), flat(0f, 60f), FloatArray(0)).second!!
        assertEquals(116.57f, faces, .1f)
        assertEquals(0f, position(at(0, 0, 0, 0), flat(0f, 60f), FloatArray(0)).second!!, .1f)
        assertEquals(180f, position(at(0, 0, 0, 180), flat(0f, 60f), FloatArray(0)).second!!, .1f)
    }

    @Test fun inAHouseHeIsWhereTheHouseIs() {
        val town = flat(-900f, 900f).also { it[0] = 5f }
        val houses = floatArrayOf(6f, 300f, 0f, 50f, 7f, 0f, 0f, 0f)
        val (spot, faces) = position(at(1, 2, 3, 90, room = 6), town, houses)
        assertEquals(356f, spot!!.x, .01f)
        assertEquals(249f, spot.y, .01f)
        assertNull("the house has a direction of its own", faces)
        assertNull("a room the map does not know", position(at(1, 2, 3, 90, room = 8), town, houses).first)
        assertEquals("outside", 206.5f, position(at(1, 2, 3, 90), town, houses).first!!.x, .01f)
        assertNull("without a map", position(at(1, 2, 3, 90, room = 6), FloatArray(0), houses).first)
    }

    @Test fun aPlaceBehindTheCameraIsNotOnTheMap() {
        val town = flat(-900f, 900f).also { it[12] = 1f; it[13] = 0f }
        assertNull(position(at(0, 0, -60, 0), town, FloatArray(0)).first)
    }

    @Test fun aMapThatDoesNotComeIsNotWaitedForLong() {
        val gauges = DragonQuestGauges()
        val v = frame(Field.Scene to 7)
        assertTrue(gauges.sample(v, 1000))
        assertFalse(gauges.sample(v, 1000 + DragonQuestGauges.WAIT_MS - 1))
        assertTrue("the page does without it", gauges.sample(v, 1000 + DragonQuestGauges.WAIT_MS))
        assertFalse(gauges.sample(v, 90_000))
        assertTrue("another place", gauges.sample(frame(Field.Scene to 8), 90_050))
        assertTrue("one without a map", gauges.sample(frame(), 90_100))
        assertFalse(gauges.sample(frame(), 90_150))
        gauges.reset()
        assertTrue(gauges.sample(v, 90_200))
    }
}
