// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.FantasyGauges.Badge
import com.armsx2.gamepanel.FantasyGauges.Form
import com.armsx2.gamepanel.FantasyGauges.Mark
import com.armsx2.gamepanel.FantasyGauges.Member
import com.armsx2.gamepanel.FantasyGauges.State
import com.armsx2.gamepanel.FantasyGauges.Turn
import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class FantasyGaugesTest {
    private companion object {
        const val MEMBER_SIZE = 6
        const val REST = 7 * MEMBER_SIZE
        const val PLACE_SIZE = 8
        const val FOE_SIZE = 4
    }

    private val gauges = PanelGame.FinalFantasyX.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private fun GamePanelFrame.put(at: Int, vararg values: Int) = also { values.copyInto(it.values, Field.Points.ordinal + at) }

    private fun letters(text: String) = text.padEnd((text.length + 3) / 4 * 4, '\u0000').chunked(4)
        .map { part -> part.foldIndexed(0) { i, sum, c -> sum or (c.code shl 8 * i) } }.toIntArray()

    // The values cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/FinalFantasyX/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter("enum class $declaration : u32").substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(State.entries.map { it.name }, names("FantasyEffect"))
        assertEquals(Form.entries.map { it.name }, names("FantasyMark"))
        assertEquals(Badge.entries.map { it.name }, names("FantasyBadge"))
        assertEquals(REST, value("FANTASY_PARTY").toInt() * MEMBER_SIZE)
        assertEquals("${PLACE_SIZE}", value("FANTASY_PLACE_SIZE"))
        assertEquals("${FantasyGauges.TURNS}", value("FANTASY_TURNS"))
        assertEquals("${Mark.UNIT.toInt()}", value("FANTASY_MARK_UNIT"))
        assertEquals("${Turn.FOES}", value("FANTASY_FOE_COUNT"))
        assertEquals("${FOE_SIZE}", value("FANTASY_FOE_SIZE"))
    }

    @Test fun aMemberIsUnpacked() {
        val states = (1 shl State.Poison.ordinal) or (1 shl State.Haste.ordinal) or (7 shl 25)
        val late = (1 shl State.Doom.ordinal - State.Scan.ordinal) or (1 shl State.Defend.ordinal - State.Scan.ordinal) or 1
        val v = frame(Field.Members to 2).put(
            MEMBER_SIZE, *letters("Kimahri"), 99999 or (100 shl 17) or (99 shl 24) or Int.MIN_VALUE, 99999 or (late shl 17), (9999 shl 16) or 9999, states)
        val member = Member(v, 1)
        assertEquals("Kimahri", member.name)
        assertEquals(99999, member.health)
        assertEquals(99999, member.mostHealth)
        assertEquals(9999, member.magic)
        assertEquals(9999, member.mostMagic)
        assertEquals(100, member.overdrive)
        assertEquals(99, member.levels)
        assertTrue(member.front)
        assertEquals("face7", member.mark)
        assertEquals("without the one that is for enemies", listOf(State.Poison, State.Haste, State.Defend, State.Doom), member.states)
        assertFalse(Member(v, 0).front)
    }

    @Test fun aNameCanHaveAccents() {
        val v = frame(Field.InFight to 1).put(0, *letters("ZoéüÀb"))
            .put(REST, 0x8110).put(REST + 6, *letters("Épée"))
        assertEquals("ZoéüÀb", Member(v, 0).name)
        assertEquals("Épée", Turn(v, 0).foe)
    }

    @Test fun aTurnHasTheGamesMark() {
        val v = frame(Field.InFight to 1)
            .put(REST, 1 or (0x8110 shl 16), 0x8201 or (0x8323 shl 16), 0x810f or (10 shl 16), 19)
            .put(REST + 6, *letters("Garm"))
            .put(REST + 10, *letters("Sinspawn Ammes"))
        val turns = List(8) { Turn(v, it) }
        assertEquals(listOf("face1", "letter", "boss", "part", "letter", "aeon", "face19"), turns.take(7).map { it.mark })
        assertEquals(listOf(null, "Garm", "Sinspawn Ammes", "", "", null, null), turns.take(7).map { it.foe })
        assertEquals(listOf(null, "B", null, "3", "A", null, null), turns.take(7).map { it.sign })
        assertEquals(listOf(false, false, false, false, false, false, false, true), turns.map { it.nobody })
    }

    @Test fun aMarkIsUnpacked() {
        val v = frame(Field.Nearby to 2).put(
            REST + PLACE_SIZE, (2 shl 28) or (2 shl 26) or ((-3 and 0x1fff) shl 13) or 4095, (15 shl 28) or (4000 shl 13) or (-4096 and 0x1fff))
        val goal = Mark(v, 0)
        assertEquals(2, goal.colour)
        assertEquals(Form.Goal, goal.form)
        assertEquals(-24f, goal.east)
        assertEquals(32760f, goal.north)
        val door = Mark(v, 1)
        assertEquals(15, door.colour)
        assertEquals(Form.Square, door.form)
        assertEquals(32000f, door.east)
        assertEquals(-32768f, door.north)
    }

    @Test fun aTapOnTheMapZooms() {
        val withMap = frame(Field.Scene to 5)
        // One corner that starts an outline, as Pictures.numbers takes it.
        val corner = intArrayOf(0, 0, 0, 0, 0x3f80, 0, 0, 0).map { it or (255 shl 24) }.toIntArray()
        val floor = Pictures(mapOf("floor" to Bitmap.createBitmap(corner, corner.size, 1, Bitmap.Config.ARGB_8888)))
        assertTrue(gauges.tapped(withMap, 334f, 442f, pictures = floor))
        assertTrue("and back", gauges.tapped(withMap, 334f, 442f, pictures = floor))
        assertFalse("a hold", gauges.tapped(withMap, 334f, 442f, true, floor))
        assertFalse("on the party", gauges.tapped(withMap, 900f, 442f, pictures = floor))
        assertFalse("where there is no map", gauges.tapped(frame(), 334f, 442f, pictures = floor))
        assertFalse("before its picture is there", gauges.tapped(withMap, 334f, 442f))
        assertFalse("in a fight", gauges.tapped(frame(Field.Scene to 5, Field.InFight to 1), 334f, 442f, pictures = floor))
    }

    @Test fun onlyTheFloorIsLoadedAgainInAnotherPlace() {
        assertTrue(gauges.stays("face1"))
        assertTrue(gauges.stays("letter0"))
        assertFalse(gauges.stays("floor"))
        assertEquals(2, gauges.ofScene)
    }

    @Test fun itsOwnMapStaysUntilThePageHasOne() {
        assertEquals(setOf(Item.Party, Item.Turns), gauges.draws(Pictures(emptyMap())))
        assertNull(Turn(frame(), 0).foe)
    }
}
