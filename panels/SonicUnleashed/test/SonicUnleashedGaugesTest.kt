// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SonicUnleashedGaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) })

    private fun page(v: GamePanelFrame, height: Float = 800f, names: List<String> = DAY + NIGHT + TEMPLE) =
        NotingPen(height, pictures(names)).also { it.page(SonicUnleashedGauges(), v) }

    @Test fun theGameKeepsWhatHasNoPictures() {
        val gauges = SonicUnleashedGauges()
        assertEquals(emptySet<Item>(), gauges.draws(pictures(emptyList())))
        assertEquals(setOf(Item.Clock, Item.Rank, Item.Party, Item.Goal, Item.Money, Item.Energy), gauges.draws(pictures(DAY)))
        assertEquals(setOf(Item.Clock, Item.Energy, Item.Map), gauges.draws(pictures(NIGHT)))
        assertEquals(setOf(Item.Money, Item.Energy, Item.Score, Item.Map), gauges.draws(pictures(TEMPLE)))
        val without = mapOf(
            "cp_sonic_00" to setOf(Item.Money, Item.Energy), "cp_sonic_04" to setOf(Item.Party), "cp_sonic_10" to setOf(Item.Goal), "cp_sonic_16" to setOf(Item.Rank),
            "cp_sonic_06" to setOf(Item.Clock, Item.Rank, Item.Party, Item.Goal),
            "cp_sonic_03" to setOf(Item.Clock, Item.Rank, Item.Party, Item.Goal, Item.Money, Item.Energy),
        )
        for ((name, items) in without) assertEquals(name, gauges.draws(pictures(DAY)) - items, gauges.draws(pictures(DAY - name)))
        for (name in NIGHT) {
            val item = if (name == "cp_evil_05") Item.Clock else if (name.startsWith("cp_ev_")) Item.Energy else Item.Map
            assertEquals(name, gauges.draws(pictures(NIGHT)) - item, gauges.draws(pictures(NIGHT - name)))
        }
        for (name in TEMPLE.filter { "medal" in it }) assertEquals(name, false, Item.Score in gauges.draws(pictures(TEMPLE - name)))
    }

    @Test fun writesTheTimeAsTheGameDoes() {
        assertEquals("0'59\"166", SonicUnleashedGauges.timeOf(59166))
        assertEquals("2'00\"000", SonicUnleashedGauges.timeOf(120000))
        assertEquals("99'59\"999", SonicUnleashedGauges.timeOf(5999999))
    }

    @Test fun hasOnlyWhatTheGameShowsNow() {
        assertEquals(listOf("RING ENERGY"), page(day()).texts.map { it.text })
        assertEquals(listOf("LIFE", "TIME"), page(night()).texts.map { it.text })
        assertEquals(listOf("LIFE"), page(night(SonicUnleashedOffsets.PARTS to SonicUnleashedGauges.HEALTH)).texts.map { it.text })
        assertEquals(emptyList<String>(), page(night(SonicUnleashedOffsets.PARTS to SonicUnleashedGauges.MAP)).texts.map { it.text })
    }

    @Test fun theClockOfTheNightIsThereWithoutTheOtherGauges() {
        val clock = night(SonicUnleashedOffsets.PARTS to (SonicUnleashedGauges.CLOCK or SonicUnleashedGauges.MAP))
        assertEquals("the digits of the day are not there", listOf("TIME"), page(clock, names = NIGHT).texts.map { it.text })
        assertEquals("a stage by day", emptyList<String>(), page(clock, names = DAY).texts.map { it.text })
    }

    @Test fun onlyTheFloorChangesWithinAStage() {
        val gauges = SonicUnleashedGauges()
        assertTrue(gauges.beside(0x12340001, 0x12345678))
        assertFalse(gauges.beside(0x12340001, 0x12360001))
        // Until the new floor is there, the page has the old one with his place on that.
        val before = night(SonicUnleashedOffsets.RING_TURN to 1)
        val next = temple(SonicUnleashedOffsets.RING_TURN to 2)
        val change = MapChange<String>()
        change.begin(beside = true)
        change.next(before, next, gauges.ofMap)
        val floor = listOf(Field.East, Field.North, Field.MapSide, Field.Turned)
        assertEquals(floor.map { before[it] }, floor.map { next[it] })
        assertEquals("the rest goes on", 2, next.values[Field.Points.ordinal + SonicUnleashedOffsets.RING_TURN])
    }

    @Test fun theGroundGoesOnFromTheBarToThePage() {
        // One line from the top of the highest bar to the end of the lowest page.
        for (i in 0..4) for (y in listOf(-190f, -124f, -48f, 0f, 800f, 924f)) assertEquals(-260f + i * 350 + (848 - y) * .42f, SonicUnleashedGauges.stripe(i, y), .01f)
    }

    @Test fun theLastSecondsAreMarked() {
        val parts = SonicUnleashedOffsets.PARTS
        assertEquals(page(night()).shapes.size + 1, page(night(parts to (0xa1 or SonicUnleashedGauges.HURRY))).shapes.size)
        assertEquals(page(night()).shapes.size, page(night(SonicUnleashedOffsets.TIME to 5000)).shapes.size)
    }

    @Test fun theGaugesOfTheNightGoByTheirValues() {
        val whole = page(night()).shapes.size
        assertEquals("nothing left", whole - 2, page(night(SonicUnleashedOffsets.VITAL to 0)).shapes.size)
        assertEquals("the lower one", whole + 2, page(night(SonicUnleashedOffsets.RAGE to 500)).shapes.size)
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(day(), night(), temple(), night(SonicUnleashedOffsets.RAGE to 1000))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private val DAY = listOf("cp_sonic_00", "cp_sonic_03", "cp_sonic_04", "cp_sonic_06", "cp_sonic_10", "cp_sonic_16")
        private val NIGHT = listOf("cp_evil_05", "cp_ev_guage00", "cp_ev_guage01", "floor", "ring")
        private val TEMPLE = listOf(
            "cp_sonic_00", "cp_sonic_03", "cp_ev_guage00", "cp_ev_guage01", "ui_sun_medals", "ui_moon_medals", "ecp_medal_num01", "ecp_medal_num02",
            "floor", "ring",
        )

        /** [floor] is where he is on the floor of the map, how far that goes, and how far it is turned. */
        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>, floor: List<Int> = List(4) { 0 }) = GamePanelFrame().also { v ->
            for ((field, value) in listOf(Field.East, Field.North, Field.MapSide, Field.Turned).zip(floor)) v.values[field.ordinal] = value
            val points = Field.Points.ordinal
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }

        /** A stage by day, past the last target. */
        internal fun day(vararg other: Pair<Int, Int>) = frame(listOf(0x17, 179786, 120000, 3, 2, 0, 0, 18, 3, 450), other)

        /** A lesson by night. */
        internal fun night(vararg other: Pair<Int, Int>) =
            frame(listOf(0xa1, 45700, 0, 0, 0, 0, 0, 0, 1, 0, 970, 0, 0, 7, 2020, 0), other, listOf(4126, 10284, 15008, 720))

        internal fun temple(vararg other: Pair<Int, Int>) =
            frame(listOf(0xd0, 147060, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 0, 6), other, listOf(-1515, -2506, 12832, 0))
    }
}

private object SonicUnleashedOffsets {
    const val PARTS = 0
    const val TIME = 1
    const val VITAL = 10
    const val RAGE = 11
    const val RING_TURN = 14
}
