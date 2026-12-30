// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class BeyondGoodAndEvilGaugesTest {
    private val points = Field.Points.ordinal

    /** On the fifth floor with somebody beside her and three things, of which she has the last one in her hand. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 5, Field.Capacity to 8, Field.Money to 8693, Field.Held to 30, Field.BagRows to 3, Field.East to 320, Field.North to 880,
            Field.Facing to 90, Field.Storey to 4, Field.Mapped to 5, Field.Words to 7, *values,
        )) v.values[field.ordinal] = value
        listOf(8, 1, 2, 4, 17, 5, 56, 0x20 or (1 shl 16), 0x143 or (1 shl 16), 0x228 or (20 shl 16)).forEachIndexed { i, value -> v.values[points + i] = value }
    }

    /** The lines as they come from the emulator: 160 characters each. */
    private fun texts(vararg lines: String) = FloatArray(lines.size * 40) { i ->
        val line = lines[i / 40].padEnd(160, '\u0000').toByteArray(Charsets.ISO_8859_1)
        ByteBuffer.wrap(line, i % 40 * 4, 4).order(ByteOrder.LITTLE_ENDIAN).float
    }

    private fun known(place: String = "Transmitter entrance", stamp: Int = 5, goal: String = "Free the victims."): Map<String, FloatArray> = mapOf(
        "texts" to texts(place, "DomZ", goal, "", "", "", "", "Camera", "Animal detector", "Starkos"),
        "layout" to floatArrayOf(-10f, 60f, 8f, Float.fromBits(stamp)), "map" to floatArrayOf(0f),
    )

    private fun drawn(
        v: GamePanelFrame, known: Map<String, FloatArray> = known(), gauges: BeyondGoodAndEvilGauges = BeyondGoodAndEvilGauges(), height: Float = 896f,
    ) = NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }

    @Test fun withAMapItIsTheLargestPart() {
        val pen = drawn(playing())
        for (text in listOf("TRANSMITTER ENTRANCE", "FLOOR 5", "OBJECTIVES", "DomZ", "Free the victims.", "17", "56", "8693", "Starkos", "20"))
            assertTrue(text, pen.has(text))
        assertFalse("the others are only pictures", pen.has("Camera"))
    }

    @Test fun withoutAMapHerThingsHaveTheRoom() {
        val pen = drawn(playing(Field.Mapped to 0))
        for (text in listOf("TRANSMITTER ENTRANCE", "Camera", "Animal detector", "Starkos", "20", "DomZ", "17", "8693")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("FLOOR 5"))
        assertTrue("a place without a name", drawn(playing(Field.Mapped to 0), known("")).has("ITEMS"))
        assertTrue("nothing at all", drawn(playing(Field.Mapped to 0, Field.BagRows to 0)).has("8693"))
    }

    @Test fun aTapBringsTheMapNear() {
        val gauges = BeyondGoodAndEvilGauges()
        val pen = drawn(playing(), gauges = gauges)
        fun middle(of: NotingPen = pen) = of.shapes.last { it.right - it.left == 36f }.let { (it.left + it.right) / 2 }
        // Her place is right of the middle of the picture's 768 pixels only when all of it is there.
        val whole = middle()
        assertTrue(pen.tapOn("TRANSMITTER ENTRANCE"))
        pen.page(gauges, playing())
        assertEquals("she is in the middle", 409.5f, middle(), 1f)
        assertTrue("$whole", whole < 400f)
        val beside = playing(Field.East to 2000)
        pen.page(gauges, beside)
        assertEquals("beside the map all of it stays", middle(drawn(beside)), middle(), .1f)
    }

    @Test fun theMachinesAreOnTheMapAndSheIsBesideIt() {
        fun size(pen: NotingPen, wide: Float) = pen.shapes.filter { it.right - it.left == wide && it.right < 812f }
        val layout = floatArrayOf(-10f, 60f, 8f, Float.fromBits(5))
        val pen = drawn(playing(), known() + ("layout" to layout + floatArrayOf(100f, 100f, 0f, 0f, 700f, 500f, 0f, 0f)))
        assertEquals(2, size(pen, 24f).size)
        // Far to the right of the picture she is still in the panel, and very far she is not.
        assertTrue(size(drawn(playing(Field.East to 2000)), 36f).all { it.right < 806f && it.left > 500f })
        assertTrue(size(drawn(playing(Field.East to 200000)), 36f).isEmpty())
    }

    @Test fun withNothingToDoTheMapHasThatRoomToo() {
        fun map(pen: NotingPen) = pen.shapes.filter { it.right < 812f }.maxOf { it.bottom }
        val nothing = known() + ("texts" to texts("Hangar", "", "", "", "", "", "", "Camera"))
        val pen = drawn(playing(), nothing)
        assertFalse(pen.has("OBJECTIVES"))
        assertEquals("both end at the same height", map(drawn(playing())), map(pen), 1f)
        assertEquals("one panel in place of two", 1, pen.shapes.count { it.right - it.left > 700f && it.right < 812f && it.bottom - it.top > 700f && it.left == 14f })
    }

    @Test fun aMapOfAnotherFloorIsNotShown() {
        assertFalse(drawn(playing(), known(stamp = 6)).has("FLOOR 5"))
        assertFalse(drawn(playing(), known(stamp = 6)).tapOn("TRANSMITTER ENTRANCE"))
        assertTrue("before the pictures are there", drawn(playing(), emptyMap()).has("8693"))
    }

    @Test fun nobodyIsWithHer() {
        fun panels(v: GamePanelFrame) = drawn(v).shapes.count { it.left > 800f && it.right - it.left > 445f && it.bottom - it.top in 112f..136f }
        assertEquals(1, panels(playing()))
        assertEquals(0, panels(playing().also { it.values[points + 1] = -1 }))
    }

    @Test fun theHeartsAreAsLargeAsFits() {
        assertEquals(1 to 56f, BeyondGoodAndEvilGauges.rowsOf(2, 270f, 150f))
        assertEquals(3 to 50f, BeyondGoodAndEvilGauges.rowsOf(15, 270f, 150f))
        for (hearts in 1..50) {
            val (rows, size) = BeyondGoodAndEvilGauges.rowsOf(hearts, 270f, 100f)
            assertTrue("$hearts", size > 0 && rows * size <= 100.1f && (hearts + rows - 1) / rows * size <= 270.1f)
        }
    }

    @Test fun aVehicleHasCrosses() {
        fun boxes(who: Int, health: Int) = drawn(playing(Field.Capacity to 4, Field.Health to health).also { it.values[points] = who }).shapes.size
        assertEquals("two boxes for each", boxes(8, 4) + 4, boxes(10, 4))
        assertEquals("and two more for a half one", boxes(8, 3) + 6, boxes(9, 3))
    }

    @Test fun eachOneHasAFace() {
        assertEquals(listOf(0x121, 0x120, 0, 0x122, 0x127, 0x123, 0), listOf(0, 1, 5, 8, 9, 10, -1).map(BeyondGoodAndEvilGauges::faceOf))
    }

    @Test fun itsTextsAndTheMapAreLoadedAgainWhenTheyChange() {
        val gauges = BeyondGoodAndEvilGauges()
        assertEquals("the two from memory, which come after the disc's", 6, gauges.changing)
        val before = gauges.painted(playing())
        assertFalse(before == gauges.painted(playing(Field.Mapped to 6)))
        assertFalse(before == gauges.painted(playing(Field.Words to 8)))
        assertEquals(before, gauges.painted(playing(Field.East to 0)))
        assertEquals(setOf(Item.Health), gauges.draws(Pictures(emptyMap())))
    }

    @Test fun nothingOutOfTheOrdinaryBreaksThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            for (value in listOf(0, -1, 1000, Int.MIN_VALUE, Int.MAX_VALUE)) {
                drawn(GamePanelFrame().also { it.values.fill(value) }, emptyMap(), height = height)
                drawn(GamePanelFrame().also { it.values.fill(value) }, known(stamp = value, goal = "word ".repeat(31)), height = height)
            }
        }
        drawn(playing(), mapOf("texts" to FloatArray(7), "layout" to FloatArray(2), "cuts" to FloatArray(9)))
        drawn(playing(), known() + ("layout" to floatArrayOf(0f, 0f, 0f, Float.fromBits(5))))
        drawn(playing(), known() + ("layout" to floatArrayOf(Float.NaN, 0f, 1f, Float.fromBits(5))))
    }
}
