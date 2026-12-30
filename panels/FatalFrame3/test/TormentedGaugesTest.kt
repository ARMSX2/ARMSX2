// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class TormentedGaugesTest {
    private val gauges = PanelGame.FatalFrame3.gauges!!()

    /** A room on each of three floors of the manor, and one in the house. The door is on the second floor, between the rooms 1 and 2. */
    private val pictures = Pictures(
        emptyMap(),
        known = mapOf(
            "rooms" to listOf(piece(1, 0), piece(2, 1), piece(2, 2, 40f), piece(3, 3), piece(6, 4), piece(2, 5, 800f)).flatten().toFloatArray(),
            "marks" to floatArrayOf(2f, 0f, 7f, 38f, 10f, 6f, 4f, 0f, 1f, 2f, -1f, -1f),
            "names" to FloatArray((19 + 125 + 69) * 10).also { name(it, 5, "The Manor of Sleep 1F"); name(it, 19 + 1, "Hearth Room"); name(it, 19 + 125 + 27, "Butterfly Key") },
        ),
    )

    private fun piece(floor: Int, room: Int, x: Float = 0f) = listOf(floor.toFloat(), room.toFloat(), 0f, 0f, 40f, 30f, x, 0f)

    /** As the emulator's side writes it: three letters to a number, by their place in the picture. */
    private fun name(to: FloatArray, row: Int, text: String) {
        for ((i, c) in text.withIndex()) {
            val code = when (c) {
                in 'A'..'Z' -> c - 'A' + 1
                in 'a'..'z' -> c - 'a' + 27
                in '0'..'9' -> c - '0' + 63
                else -> 0
            }
            to[row * 10 + i / 3] += (code shl i % 3 * 8).toFloat()
        }
    }

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also {
        val usual = listOf(
            Field.Health to 5000, Field.Capacity to 9500, Field.Storey to 2, Field.Room to 1, Field.Area to 5, Field.East to 200, Field.North to 100,
            Field.TormentedLenses to 0x1fff, Field.TormentedFlash to -1, Field.TormentedStone to -1, Field.Score to 500,
        )
        for ((f, v) in usual + values) it.values[f.ordinal] = v
    }

    private fun GamePanelFrame.put(at: Int, number: Int, bits: Int, value: Int) = also {
        val word = Field.Points.ordinal + at + number / (32 / bits)
        it.values[word] = it.values[word] or (value shl number % (32 / bits) * bits)
    }
    private fun GamePanelFrame.known(vararg rooms: Int) = also { for (room in rooms) it.put(0, room, 2, 2) }
    private fun GamePanelFrame.thing(number: Int, count: Int) = put(14, number, 8, count)

    private fun drawn(v: GamePanelFrame): NotingPen = NotingPen(896f, pictures).also { it.page(gauges, v) }
    private fun texts(v: GamePanelFrame) = drawn(v).texts.map { it.text }

    @Test fun itNamesThePlaceAndTheRoom() {
        val now = texts(frame().known(1))
        assertTrue("$now", "The Manor of Sleep 1F" in now && "Hearth Room" in now)
        assertFalse("Hearth Room" in texts(frame(Field.Room to -1).known(1)))
    }

    @Test fun itHasTheFloorsWithARoomThatSheKnows() {
        val now = texts(frame().known(0, 1, 3, 4))
        assertEquals(listOf("2F", "1F", "B1F"), now.filter { it.endsWith("F") && it.length < 4 })
        assertEquals("one floor alone needs no list", emptyList<String>(), texts(frame().known(1)).filter { it.length < 4 && it.endsWith("F") })
    }

    @Test fun aTapShowsAnotherFloorUntilSheChangesHers() {
        val v = frame().known(0, 1, 2, 3).put(8, 7, 2, 1)
        fun doors(pen: NotingPen) = pen.shapes.count { it.right - it.left < 60 && it.bottom - it.top < 40 && it.right < 660 }
        val before = doors(drawn(v))
        assertTrue(before > 0)
        assertTrue(drawn(v).tapOn("2F"))
        assertEquals("the door is not on that one", 0, doors(drawn(v)))
        assertTrue(drawn(v).tapOn("1F"))
        assertEquals(before, doors(drawn(v)))
        drawn(v).tapOn("2F")
        gauges.sample(frame(Field.Storey to 3), 0)
        gauges.sample(v, 1)
        assertEquals(before, doors(drawn(v)))
    }

    @Test fun aTapOnTheMapBringsItNear() {
        val v = frame().known(1, 2, 5).put(8, 7, 2, 1)
        fun door(): Float = drawn(v).shapes.filter { it.right < 780 && it.right - it.left < 60 }.maxOf { it.right - it.left }
        val far = door()
        assertTrue(drawn(v).tap(300f, 300f, false))
        assertTrue(door() > 3 * far)
        assertTrue(drawn(v).tap(300f, 300f, false))
        assertEquals(far, door(), .01f)
    }

    @Test fun aTapOnTheThingsNamesThem() {
        val v = frame().known(1).thing(27, 1).thing(5, 3)
        assertFalse("Butterfly Key" in texts(v))
        val pen = drawn(v)
        assertTrue(pen.tap(1000f, 800f, false))
        assertTrue("Butterfly Key" in texts(v))
        assertTrue("on the list it is back at the map", drawn(v).tap(300f, 300f, false))
        assertFalse("Butterfly Key" in texts(v))
    }

    @Test fun withoutAMapItHasTheThings() {
        val v = frame(Field.Storey to 2).thing(27, 1)
        assertTrue("Butterfly Key" in texts(v))
        assertFalse(drawn(v).tap(300f, 300f, false))
    }

    @Test fun onlyWhoHasAFlashSeesOne() {
        assertTrue("Flash 4" in texts(frame(Field.TormentedFlash to 4)))
        assertTrue(texts(frame()).none { it.startsWith("Flash") })
    }

    @Test fun itHasTheFilmsThatThereAreAndTheOneInTheCamera() {
        val v = frame(Field.Held to 2).thing(0, 99).thing(1, 24)
        val now = texts(v)
        assertTrue("$now", listOf("07", "99", "14", "24", "61", "0").all { it in now })
        assertFalse("$now", "90" in now || "00" in now)
    }

    @Test fun atTheBeginningThereIsNoListOfWhatSheLacks() {
        val nothing = frame(Field.TormentedLenses to 0, Field.Held to -1, Field.Score to 0)
        for (now in listOf(texts(nothing), texts(frame(Field.TormentedLenses to 0, Field.Held to -1, Field.Score to 0).thing(64, 1)))) {
            assertTrue("$now", "Rei" in now)
            assertFalse("$now", "Camera" in now || "Tools" in now)
        }
        for (more in listOf(frame().known(1), frame().thing(0, 5), frame().thing(5, 1))) {
            val now = texts(more)
            assertTrue("$now", "Camera" in now && "Tools" in now)
        }
    }

    @Test fun aLongListOfThingsHasPages() {
        val v = frame().known(1)
        for (i in 5 until 69) v.thing(i, 10 + i)
        val list = Regex("\\(\\d+\\)$")
        val seen = mutableListOf<String>()
        assertEquals(0, texts(v).count { list.containsMatchIn(it) })
        assertTrue(drawn(v).tap(1000f, 800f, false))
        repeat(2) {
            val now = drawn(v).texts.filter { list.containsMatchIn(it.text) }
            assertTrue("${now.size}", now.size in 20..40)
            for (one in now) assertEquals(one.text, 1, now.count { abs(it.left - one.left) < 200 && abs(it.y - one.y) < 45 })
            seen += now.map { it.text }
            assertTrue(drawn(v).tap(300f, 300f, false))
        }
        assertEquals("every one once", 64, seen.toSet().size)
        assertEquals("back at the map", 0, texts(v).count { list.containsMatchIn(it) })
    }

    @Test fun onlyWhoHasTheStoneSeesItsBar() {
        fun bars(v: GamePanelFrame) = drawn(v.known(1)).shapes.count { it.bottom - it.top in 19.9f..20.1f && it.left > 900 }
        assertEquals(0, bars(frame()))
        assertEquals("only what is under it", 1, bars(frame(Field.TormentedStone to 0)))
        assertEquals(2, bars(frame(Field.TormentedStone to 500)))
    }

    @Test fun noFilmIsMarkedWithoutTheCamera() {
        fun frames(v: GamePanelFrame) = drawn(v.known(1)).shapes.count { it.left > 800 && it.bottom - it.top > 150 && it.right - it.left < 100 }
        assertTrue(frames(frame(Field.Held to 1)) > 0)
        assertEquals(0, frames(frame(Field.Held to -1)))
    }

    @Test fun itHasTheLensesByTheirLetters() {
        val now = texts(frame(Field.TormentedLenses to 0x3f80))
        assertTrue("$now", "Bs" in now && "Pr" in now && "Zr" !in now)
        assertTrue(texts(frame(Field.TormentedLenses to 0x0000)).none { it == "Bs" })
    }
}
