// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class SlyGaugesTest {
    private companion object {
        const val JOB = 12
        const val JOB_SIZE = 6
        const val LINES = 18
        const val LINE_SIZE = 9
        const val GADGETS = 45
        const val GADGET_SIZE = 6
    }

    private val gauges = PanelGame.Sly3.gauges!!()

    private fun frameWith(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((field, value) in values) it.values[field.ordinal] = value }

    // The reader and the page have to agree on where the parts are.
    @Test fun theTextsAreWhereTheReaderPutsThem() {
        val name = "panels/Sly3/Layout.h"
        val header = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, name) }.first { it.isFile }.readText()
        fun value(of: String) = header.substringAfter("$of = ").substringBefore(';')
        fun namesOf(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        assertEquals("${SlyGauges.MARK_COUNT}", value("SLY_MARK_COUNT"))
        assertEquals("${JOB_SIZE}", value("SLY_JOB_SIZE"))
        assertEquals("${LINE_SIZE}", value("SLY_LINE_SIZE"))
        assertEquals("${SlyGauges.LINE_COUNT}", value("SLY_LINE_COUNT"))
        assertEquals("${GADGET_SIZE}", value("SLY_GADGET_SIZE"))
        assertEquals(2 * SlyGauges.MARK_COUNT, JOB)
        assertEquals(JOB + JOB_SIZE, LINES)
        assertEquals(LINES + SlyGauges.LINE_COUNT * LINE_SIZE, GADGETS)
        assertTrue(GADGETS + 3 * GADGET_SIZE <= GamePanelFrame.POINT_COUNT)
        assertEquals(namesOf("enum class SlyThief"), SlyGauges.Thief.entries.map { it.name })
        assertEquals(namesOf("enum class SlyMark"), SlyGauges.SlyMark.entries.map { it.name })
    }

    @Test fun itLeavesOutTheGaugesItDraws() {
        assertEquals(setOf(Item.Health, Item.Magic, Item.Money), gauges.draws(Pictures(emptyMap())))
    }

    @Test fun aGadgetHasItsNumberAndItsPrice() {
        val frame = frameWith(Field.GadgetL1 to (25 or (5 shl 8)), Field.GadgetR2 to (34 or (1 shl 8) or (1 shl 16)))
        val (first, none, last) = List(3) { SlyGauges.Gadget(frame, it) }
        assertEquals(listOf(25, 5, false, "25"), listOf(first.number, first.cost, first.held, first.picture))
        assertEquals(0, none.number)
        assertEquals("both levels of the shadow power look the same", listOf(34, 1, true, "32"), listOf(last.number, last.cost, last.held, last.picture))
    }

    @Test fun aMarkHasItsPlaceAndItsKind() {
        val frame = GamePanelFrame()
        frame.values[Field.Points.ordinal + 2] = (-2293 shl 16) or (3079 and 0xffff)
        frame.values[Field.Points.ordinal + 3] = 2
        frame.values[Field.Points.ordinal + 5] = 77
        val mark = SlyGauges.Mark(frame, 1)
        assertEquals(listOf(-2293, 3079), listOf(mark.east, mark.north))
        assertEquals(SlyGauges.SlyMark.Goal, mark.kind)
        assertEquals("a kind there is not", SlyGauges.SlyMark.Goal, SlyGauges.Mark(frame, 2).kind)
    }

    @Test fun aLongNameTakesTwoLines() {
        assertEquals(listOf("Mega", "Jump"), SlyGauges.split("Mega Jump"))
        assertEquals(listOf("Smoke", "Bomb"), SlyGauges.split("Smoke Bomb"))
        assertEquals(listOf("Photographer", "Disguise"), SlyGauges.split("Photographer Disguise"))
        assertEquals(listOf("Shadow Power", "Level 1"), SlyGauges.split("Shadow Power Level 1"))
        assertEquals(listOf("Raging", "Inferno Flop"), SlyGauges.split("Raging Inferno Flop"))
        assertEquals(listOf("Encyclopaedia"), SlyGauges.split("Encyclopaedia"))
        assertEquals(listOf(""), SlyGauges.split(""))
    }

    @Test fun onlyAMapZooms() {
        val outside = frameWith(Field.Scene to 3, Field.GadgetL1 to 25)
        assertTrue(gauges.tapped(outside, 300f, 300f))
        assertFalse("the portrait", gauges.tapped(outside, 900f, 300f))
        assertFalse("the gadgets", gauges.tapped(outside, 300f, 790f))
        assertFalse(gauges.tapped(frameWith(Field.Scene to 0), 300f, 300f))
    }

    @Test fun anotherAreaHasAnotherMap() {
        assertFalse(gauges.stays("map"))
        assertFalse(gauges.stays("place"))
        for (name in listOf("sly", "letters", "titles", "25", "beacon", "coin")) assertTrue(name, gauges.stays(name))
        assertEquals("the first part after the disc's", 2, gauges.ofScene)
    }

    @Test fun somebodyElseHasAnotherSign() {
        assertEquals("the third part after the disc's", 8, gauges.changing)
        val asked = SlyGauges.Thief.entries.map { gauges.painted(frameWith(Field.Thief to it.ordinal)) }
        assertEquals(asked, asked.distinct())
        assertFalse(0 in asked)
        assertEquals(asked.size, SlyGauges.Thief.entries.map { it.sign }.distinct().size)
    }
}
