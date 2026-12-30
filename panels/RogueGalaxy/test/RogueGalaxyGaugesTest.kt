// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.RogueGalaxyGauges.Mark
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class RogueGalaxyGaugesTest {
    private companion object {
        const val NAME_SIZE = 10
    }

    /** The values of each of the party: GamePanels::RogueMember. */
    private enum class Member { WHO, LEVEL, HEALTH, HEALTH_CAP, ABILITY, ABILITY_CAP, EXPERIENCE, NEEDED, ACTION }

    private val gauges = PanelGame.RogueGalaxy.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    // The values of the party, the name and the marks cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/RogueGalaxy/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter("$declaration : u32").substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';')
        assertEquals(Member.entries.map { "ROGUE_${it.name}" } + "ROGUE_MEMBER_SIZE", names("enum RogueMember"))
        assertEquals(Mark.entries.map { it.name }, names("enum class RogueMark"))
        assertEquals("${RogueGalaxyGauges.PARTY}", value("ROGUE_PARTY"))
        assertEquals("${RogueGalaxyGauges.FULL_ACTION}", value("ROGUE_FULL_ACTION"))
        assertEquals("${NAME_SIZE}", value("ROGUE_NAME_SIZE"))
        assertEquals("${RogueGalaxyGauges.CELL.toInt()}", value("ROGUE_CELL"))
        assertEquals("ROGUE_PARTY * ROGUE_MEMBER_SIZE", value("ROGUE_NAME"))
        assertEquals("ROGUE_NAME + ROGUE_NAME_SIZE", value("ROGUE_MARKS"))
    }

    @Test fun onlyTheMapIsLoadedAgainAsItIsExplored() {
        assertEquals(2, gauges.changing)
        assertEquals(701, gauges.painted(frame(Field.Unexplored to 700, Field.Money to 5)))
        assertEquals("all of it explored", 1, gauges.painted(frame(Field.Unexplored to 0)))
        assertEquals("no map", 0, gauges.painted(frame(Field.Unexplored to -1)))
    }

    @Test fun aTapOnTheMapZooms() {
        val withMap = frame(Field.Scene to 2)
        assertTrue(gauges.tapped(withMap, 334f, 442f))
        assertTrue("and back", gauges.tapped(withMap, 334f, 442f))
        assertFalse("a hold", gauges.tapped(withMap, 334f, 442f, true))
        assertFalse("on the party", gauges.tapped(withMap, 900f, 442f))
        assertFalse("where there is no map", gauges.tapped(frame(), 334f, 442f))
    }
}
