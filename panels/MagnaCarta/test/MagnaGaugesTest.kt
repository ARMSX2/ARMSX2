// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class MagnaGaugesTest {
    private companion object {
        const val MEMBER = 2
        const val FIGHTS = 1 shl 24
        const val TEXT_AT = 22
        const val TEXT_SIZE = 6
        const val MARK_AT = 28
        const val FIGHTER_AT = MARK_AT
        const val FIGHTER = 11
        const val NAME = 5
        const val KNOWN = 1 shl 7
        const val CHOSEN = 1 shl 8
    }

    private val gauges = MagnaGauges()

    private fun member(who: Int, level: Int, health: Int, most: Int, fights: Boolean = true, gained: Int = 0) =
        listOf(who or (level shl 8) or (gained shl 16) or (if (fights) FIGHTS else 0), most shl 16 or health)

    private fun frame(vararg values: Pair<Field, Int>, place: String = "", members: List<List<Int>> = emptyList()) = GamePanelFrame().also { v ->
        for ((f, value) in values) v.values[f.ordinal] = value
        place.forEachIndexed { i, c -> v.values[Field.Points.ordinal + TEXT_AT + i / 4] += c.code shl i % 4 * 8 }
        members.flatten().forEachIndexed { i, value -> v.values[Field.Points.ordinal + i] = value }
        v.values[Field.Members.ordinal] = members.size
    }

    private val calintz = member(0, 5, 337, 337)
    private val eonis = member(8, 6, 60, 301)
    private val serina = member(12, 40, 999, 2000, fights = false)

    private fun drawn(v: GamePanelFrame, height: Float = 896f) = NotingPen(height).also { it.page(gauges, v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/MagnaCarta/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        val numbers = Regex("(MAGNA_\\w+) = ([^,;]+)").findAll(header).associate { it.groupValues[1] to it.groupValues[2] }
        assertEquals("${MagnaGauges.MEMBERS}", numbers["MAGNA_MEMBERS"])
        assertEquals("${MEMBER}", numbers["MAGNA_PERSON_SIZE"])
        assertEquals("MAGNA_MEMBERS * MAGNA_PERSON_SIZE", numbers["MAGNA_TEXT_AT"])
        assertEquals(MagnaGauges.MEMBERS * MEMBER, TEXT_AT)
        assertEquals("${TEXT_SIZE}", numbers["MAGNA_TEXT_SIZE"])
        assertEquals("MAGNA_TEXT_AT + MAGNA_TEXT_SIZE", numbers["MAGNA_MARK_AT"])
        assertEquals(TEXT_AT + TEXT_SIZE, MARK_AT)
        assertEquals("${MagnaGauges.MARKS}", numbers["MAGNA_MARKS"])
        assertEquals("${MagnaGauges.FACES}", numbers["MAGNA_FACES"])
        assertEquals("1 << 24", numbers["MAGNA_FIGHTS"])
        assertEquals("MAGNA_MARK_AT", numbers["MAGNA_FIGHTER_AT"])
        assertEquals(MARK_AT, FIGHTER_AT)
        assertEquals("${FIGHTER}", numbers["MAGNA_FIGHTER_SIZE"])
        assertEquals("${NAME}", numbers["MAGNA_NAME_SIZE"])
        assertEquals(listOf("1 << 4", "1 << 7", "1 << 8"), listOf("MAGNA_CROSS", "MAGNA_KNOWN", "MAGNA_CHOSEN").map { numbers[it] })
        assertEquals(listOf(1 shl 7, 1 shl 8), listOf(KNOWN, CHOSEN))
        assertEquals(1 shl 24, FIGHTS)
        val letters = MagnaGauges.LETTERS.sheet.characters
        assertEquals((' '..'~').joinToString(""), letters)
        assertTrue("MAGNA_LETTERS = \"${letters.replace("\\", "\\\\").replace("\"", "\\\"")}\"" in header)
    }

    @Test fun thePartyHasItsNamesAndNumbers() {
        val pen = drawn(frame(Field.Money to 1250, place = "Headquarters", members = listOf(calintz, eonis, serina)))
        for (text in listOf("Headquarters", "1250 Sid", "Calintz", "337/337", "5", "Eonis", "60/301", "6", "Serina", "40")) assertTrue(text, pen.has(text))
        assertFalse("one who does not fight has only a gauge", pen.has("999/2000"))
        assertFalse(pen.has("LEADERSHIP"))
    }

    @Test fun theMapTakesItsRoomOnlyWhereThereIsOne() {
        fun right(scene: Int) = drawn(frame(Field.Scene to scene, members = listOf(calintz, eonis))).texts.first { it.text == "337/337" }.right
        assertTrue(right(0) > 700)
        assertTrue(right(4721) < 660)
    }

    @Test fun allOfThePartyFit() {
        for (height in listOf(800f, 896f, 1050f)) {
            val all = List(3) { calintz } + List(8) { serina }
            val pen = drawn(frame(Field.Money to 9999999, Field.Scene to 1, place = "The Great Temple of the ", members = all), height)
            assertEquals(8, pen.texts.count { it.text == "Serina" })
            assertEquals(3, pen.texts.count { it.text == "Calintz" })
        }
    }

    @Test fun aTownHasNoChi() {
        fun lowest(chi: Int) = drawn(frame(Field.MagnaChi to chi, members = listOf(calintz, eonis))).shapes.maxOf { it.bottom - it.top }
        assertTrue("the plates have its room", lowest(-1) > lowest(0))
    }

    private fun GamePanelFrame.fighter(i: Int, skill: Int, name: String, style: String) = also {
        val at = Field.Points.ordinal + FIGHTER_AT + i * FIGHTER
        it.values[at] = skill
        for ((text, from) in listOf(name to at + 1, style to at + 1 + NAME)) text.forEachIndexed { k, c -> it.values[from + k / 4] += c.code shl k % 4 * 8 }
    }

    @Test fun aFightHasBothSidesAndEachFighter() {
        val v = frame(
            Field.InFight to 1, Field.MagnaLead to 1000, Field.MagnaLeadCost to 1000, Field.MagnaFoeLead to 250, Field.MagnaFoeLeadCost to 411,
            members = listOf(calintz, eonis, serina),
        ).fighter(0, 4 or 16 or KNOWN or CHOSEN, "Azure Blade", "Ten'en Hisho").fighter(1, 0, "", "Healing")
        val pen = drawn(v)
        for (text in listOf("E", "P", "Calintz", "337/337", "Ten'en Hisho", "Azure Blade", "Eonis", "60/301", "Healing")) assertTrue(text, pen.has(text))
        assertFalse("only those who fight", pen.has("Serina"))
        assertFalse(pen.has("500 Sid"))
    }

    @Test fun nothingMovesWhileAFightGoesOn() {
        fun places(health: Int, lead: Int, chi: Int) = drawn(
            frame(Field.InFight to 1, Field.MagnaLead to lead, Field.MagnaChi to chi, members = listOf(member(0, 5, health, 337))),
        ).texts.map { it.y to it.size }
        assertEquals(places(337, 0, 0), places(1, 1000, 0x66666666))
    }

    @Test fun somebodyUnknownHasNoName() {
        val pen = drawn(frame(members = listOf(member(200, 3, 10, 20), member(2, 4, 1, 0))))
        assertTrue(pen.has("10/20"))
        assertTrue("never a share of nothing", pen.has("1/1"))
    }

    @Test fun whatThePageDrawsLeavesTheGamesScreen() {
        fun drawn(vararg pictures: String) = gauges.draws(Pictures(emptyMap(), known = pictures.associateWith { FloatArray(0) }))
        assertEquals("the chi and the map are pictures", setOf(Item.Party), drawn())
        assertEquals(setOf(Item.Party, Item.Energy), drawn("lights"))
        assertEquals(setOf(Item.Party, Item.Energy, Item.Map), drawn("lights", "map"))
        assertTrue(gauges.stays("letters"))
        assertFalse(gauges.stays("map"))
    }
}
