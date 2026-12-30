// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class EverybodysGolf4GaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) })

    /** Without the game's letters, the page has others that are noted. */
    private fun page(v: GamePanelFrame, height: Float = 800f, names: List<String> = ALL - "font") =
        NotingPen(height, pictures(names)).also { it.page(EverybodysGolf4Gauges(), v) }

    private fun texts(v: GamePanelFrame) = page(v).texts.map { it.text }

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = EverybodysGolf4Gauges().draws(pictures(names))
        val all = setOf(Item.Goal, Item.Altitude, Item.Compass, Item.Speed, Item.Weapon, Item.Score)
        assertEquals(all, drawn(ALL))
        assertEquals(emptySet<Item>(), drawn(ALL - "font"))
        for (name in listOf("clubs", "putter")) assertEquals(name, all - Item.Weapon, drawn(ALL - name))
        for (name in listOf("ring", "face 0")) assertEquals(name, all - Item.Score, drawn(ALL - name))
        assertEquals("nobody else plays in a tournament", all, drawn(ALL - "face 1"))
    }

    @Test fun aTurnTakesNothingOffThePage() {
        val gauges = EverybodysGolf4Gauges()
        assertEquals(ALL, ALL.filter { gauges.stays(it) })
        assertTrue(gauges.beside(0x40000001, 0x40000002))
        // The emulator's side has the textures in this order, from the second bit on, and a test there says so too.
        assertEquals("the letters and the ring are the same for all", ALL - "font" - "ring", ALL.filterIndexed { i, _ -> gauges.ofScene shr 1 + i and 1 != 0 })
    }

    @Test fun theColouredLettersHaveNoOutline() {
        val letters = listOf(0xffffffff, 0xff000000, 0x00ffffff, 0x80ffffff).map { EverybodysGolf4Gauges.inkOf(it.toInt()) }
        assertEquals(listOf(255, 0, 0, 128), letters.map { it ushr 24 })
        assertTrue(letters.all { it and 0xffffff == 0xffffff })
        assertEquals("nothing to make it from", emptySet<String>(), EverybodysGolf4Gauges().pictures(emptyMap()).keys)
    }

    @Test fun theWordsAreThoseOfTheGame() {
        assertEquals(
            listOf("1", "PAR4", "404y", "HEIGHT", "\u008714y", "2m", "WIND", "EVEN", "3rd Stroke", "-60 pts", "EVEN", "2nd Stroke", "1W", "232y", "Remaining", "398y"),
            texts(tee()),
        )
        assertEquals(listOf("SHOT", "111.69y"), texts(flight()).takeLast(2))
        assertEquals(listOf("PT", "10m", "Remaining", "5.5m"), texts(putt()).takeLast(4))
        assertTrue(texts(putt(EverybodysGolf4Offsets.PARTS to 0xf5, EverybodysGolf4Offsets.FLIGHT to 407)).contains("4.07m"))
        assertTrue(texts(tee(EverybodysGolf4Offsets.HANDICAP to 13)).contains("HC13"))
        assertTrue("a wind that he has to guess", texts(tee(EverybodysGolf4Offsets.PARTS to 0xbf)).contains("?m"))
    }

    @Test fun foreUsesItsOwnLettersAndFeet() {
        val letters = EverybodysGolf4Gauges.US_LETTERS
        for ((text, cells) in mapOf("PAR4" to listOf(47, 32, 49, 20), "1W" to listOf(17, 54), "↓↑±~" to listOf(95, 111, 27, 31)))
            assertEquals(text, cells, text.map { letters.indexOf(it) })
        val frame = putt(EverybodysGolf4Offsets.HEIGHT to 0x302e3040, EverybodysGolf4Offsets.HEIGHT + 1 to 0x7e37,
            EverybodysGolf4Offsets.RANGE to 40, EverybodysGolf4Offsets.LEFT to 77, EverybodysGolf4Offsets.LEFT_UNIT to 6)
        val pen = NotingPen(800f, pictures(ALL - "font"))
        pen.page(EverybodysGolf4Gauges(us = true), frame)
        val texts = pen.texts.map { it.text }
        assertTrue(texts.toString(), texts.containsAll(listOf("↑0.07ft", "40ft", "7.7ft")))
        assertEquals("1240ft", EverybodysGolf4Gauges.leftOf(1240, 5))
        assertEquals("±0", EverybodysGolf4Gauges.scoreOf(0, false, us = true))
    }

    @Test fun thePageHasOnlyWhatTheGameShows() {
        val parts = EverybodysGolf4Offsets.PARTS
        val first = EverybodysGolf4Offsets.PLAYERS_FIRST
        fun without(bit: Int) = texts(tee(parts to (0xb7 and bit.inv())))
        val all = texts(tee())
        assertEquals(all.drop(3), without(1))
        assertEquals(all - "HEIGHT" - "\u008714y", without(2))
        assertEquals(all - "2m" - "WIND", without(4))
        assertEquals(all.dropLast(4), without(0x10))
        assertEquals(all.dropLast(2), without(0x20))
        assertEquals("the second player", 14, texts(tee(first + 5 to 0)).size)
        assertEquals("no stroke yet", 15, texts(tee(first + 7 to 0)).size)
        assertTrue(texts(tee(first to 3, first + 1 to -4, first + 4 to 21)).containsAll(listOf("-4", "21st Rank")))
    }

    @Test fun theNumbersReadAsInTheGame() {
        val scores = mapOf(0 to "EVEN", 1 to "1UP", -2 to "2DW")
        for ((score, text) in scores) assertEquals(text, EverybodysGolf4Gauges.scoreOf(score, true))
        for ((score, text) in mapOf(0 to "\u008b0", 3 to "+3", -5 to "-5", 999 to "+999", 1000 to "---")) assertEquals(text, EverybodysGolf4Gauges.scoreOf(score, false))
        for ((number, text) in mapOf(1 to "1st", 2 to "2nd", 3 to "3rd", 4 to "4th", 11 to "11th", 12 to "12th", 13 to "13th", 21 to "21st", 112 to "112th", 122 to "122nd"))
            assertEquals(text, EverybodysGolf4Gauges.ordinal(number))
        val left = listOf("398y", "39.8y", "398m", "39.8m", "398cm")
        for ((unit, text) in left.withIndex()) assertEquals(text, EverybodysGolf4Gauges.leftOf(398, unit))
        fun heightOf(first: Int, second: Int): String {
            val v = GamePanelFrame()
            v.values[Field.Points.ordinal + 7] = first
            v.values[Field.Points.ordinal + 8] = second
            return EverybodysGolf4Frame(v).height
        }
        assertEquals("abcdefgh", heightOf(0x64636261, 0x68676665))
        assertEquals("\u0089", heightOf(0x620089, 0x65))
    }

    @Test fun everythingFitsOnThePage() {
        val first = EverybodysGolf4Offsets.PLAYERS_FIRST
        val full = arrayOf(
            EverybodysGolf4Offsets.PARTS to 0xf7, EverybodysGolf4Offsets.HOLE to 18, EverybodysGolf4Offsets.HANDICAP to 18, EverybodysGolf4Offsets.FLIGHT to 39999,
            EverybodysGolf4Offsets.WIND to 12, first + 1 to -18, first + 2 to 99, first + 3 to -9999, first + 6 to 18, first + 7 to 99,
        )
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(tee(), flight(), putt(), tee(*full))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private val ALL = listOf("font", "ring", "face 0", "face 1", "clubs", "putter")

        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }

        /** The third stroke, from the tee again. */
        internal fun tee(vararg other: Pair<Int, Int>) = frame(listOf(0xb7, 1, 4, 0, 404, 2, 1138, 0x79343187, 0, 0, 232, 398, 0, 0, 27, 0, 3, -60, 0, 9, 0, 2), other)

        /** The other player's ball is in the air. */
        internal fun flight(vararg other: Pair<Int, Int>) = frame(listOf(0xf5, 1, 4, 0, 404, 2, 987, 0, 0, 1, 200, 188, 0, 11169, 25, 0, 10, -60, 0, 11, 0, 2), other)

        internal fun putt(vararg other: Pair<Int, Int>) = frame(listOf(0xb7, 1, 4, 0, 404, 2, 2418, 0x6d63308b, 0, 13, 10, 55, 3, 0, 25, 0, 12, -60, 0, 11, 0, 3), other)
    }
}

internal object EverybodysGolf4Offsets {
    const val PARTS = 0
    const val HOLE = 1
    const val HANDICAP = 3
    const val WIND = 5
    const val HEIGHT = 7
    const val RANGE = 10
    const val LEFT = 11
    const val LEFT_UNIT = 12
    const val FLIGHT = 13
    const val PLAYERS_FIRST = 14
}
