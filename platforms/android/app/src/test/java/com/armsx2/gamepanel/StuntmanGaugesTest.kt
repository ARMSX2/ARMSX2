// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class StuntmanGaugesTest {
    private val gauges = StuntmanGauges()

    private fun frame(vararg values: Pair<Field, Int>, name: String = "", stunts: List<Int> = emptyList()) = GamePanelFrame().also { v ->
        for ((f, value) in values) v.values[f.ordinal] = value
        name.forEachIndexed { i, c -> v.values[Field.Points.ordinal + StuntmanGauges.NAME_AT + i / 4] += c.code shl i % 4 * 8 }
        stunts.forEachIndexed { i, stunt -> v.values[Field.Points.ordinal + i] = stunt }
        if (stunts.isNotEmpty()) v.values[Field.StuntmanStunts.ordinal] = stunts.size
    }

    private fun stunt(share: Int, state: Int = 0, icon: Int = -1) = share or (icon + 1 shl 8) or (state shl 18)

    private val scene = arrayOf(
        Field.Scene to 1, Field.Level to 4, Field.Speed to 37, Field.Condition to 1000, Field.LapTime to 18330, Field.Shown to 5, Field.Score to 5,
        Field.StuntmanNeeded to 75,
    )

    private fun drawn(v: GamePanelFrame, height: Float = 896f) = NotingPen(height).also { it.page(gauges, v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        assertEquals(
            listOf(
                "None", "London", "Egypt", "Switzerland", "Bangkok", "Monaco", "Louisiana", "Show1", "Show2", "Show3", "Show4", "Show5", "DrivingGames",
                "Constructor",
            ),
            names("enum class StuntmanPoster : u8"),
        )
        assertEquals(listOf("Tokens = ${StuntmanGauges.TOKENS}", "Gates", "Laps"), names("enum class StuntmanTest : s32"))
        assertEquals(StuntmanGauges.TOKENS + 1, StuntmanGauges.GATES)
        assertEquals(StuntmanGauges.TOKENS + 2, StuntmanGauges.LAPS)
        assertEquals(
            listOf("STUNTMAN_CLOCK = ${StuntmanGauges.CLOCK}", "STUNTMAN_COUNTDOWN = ${StuntmanGauges.COUNTDOWN}", "STUNTMAN_DAMAGE = ${StuntmanGauges.DAMAGE}"),
            names("enum StuntmanDisplay : s32"),
        )
        assertTrue("STUNTMAN_STUNTS = ${StuntmanGauges.STUNTS}, STUNTMAN_ICONS = 27, STUNTMAN_ICON_SHIFT = 8;" in header)
        assertEquals(1 shl 16, StuntmanGauges.MIRRORED)
        assertEquals(1 shl 17, StuntmanGauges.UPRIGHT)
        assertTrue("STUNTMAN_MIRRORED = 1 << 16, STUNTMAN_UPRIGHT = 1 << 17;" in header)
        val states = "STUNTMAN_ACTIVE = ${StuntmanGauges.ACTIVE} << 18, STUNTMAN_DONE = ${StuntmanGauges.DONE} << 18, STUNTMAN_MISSED = ${StuntmanGauges.MISSED} << 18;"
        assertTrue(states in header)
        assertTrue("STUNTMAN_NAME_AT = ${StuntmanGauges.NAME_AT}, STUNTMAN_NAME_SIZE = ${StuntmanGauges.NAME_SIZE};" in header)
        assertTrue("STUNTMAN_LETTERS = \"${StuntmanGauges.LETTERS.sheet.characters}\"" in header)
    }

    @Test fun aSceneHasItsNameItsClockAndWhatIsNeeded() {
        val pen = drawn(frame(*scene, name = "Fink In The Drink", stunts = listOf(5, 5, 5, 10, 25, 50).map { stunt(it) }))
        for (text in listOf("TOOTHLESS IN WAPPING  -  SCENE 4", "FINK IN THE DRINK", "TC", "00:18:33", "5%", "75%", "DONE", "NEEDED", "037", "MPH", "DAMAGE", "STUNT"))
            assertTrue(text, pen.has(text))
        assertEquals("the percent and three stunts with as many", 4, pen.texts.count { it.text == "5%" })
        for (text in listOf("10%", "25%", "50%")) assertEquals(text, 1, pen.texts.count { it.text == text })
    }

    @Test fun whatTheGameDoesNotShowIsNotThere() {
        val none = drawn(frame(*scene, Field.Shown to 0))
        for (text in listOf("TC", "00:18:33", "DAMAGE", "DONE", "NEEDED")) assertFalse(text, none.has(text))
        assertTrue(drawn(frame(*scene, Field.Shown to 4)).has("DAMAGE"))
        assertFalse(drawn(frame(*scene, Field.TimeLeft to 450)).has("04:50"))
        assertTrue(drawn(frame(*scene, Field.Shown to 7, Field.TimeLeft to 450)).has("04:50"))
    }

    @Test fun everyKindOfSceneHasATitle() {
        fun title(poster: Int, number: Int, event: Int = 0, name: String = "") = drawn(frame(Field.Scene to poster, Field.Level to number, Field.Event to event, name = name))
        assertTrue(title(6, 2, name = "The Corkscrew").let { it.has("A WHOOPIN' AND A HOLLERIN'  -  SCENE 2") && it.has("THE CORKSCREW") })
        assertTrue(title(8, 2, name = "Car Dominoes").let { it.has("ARENA SHOW 2") && it.has("CAR DOMINOES") })
        assertTrue(title(12, 3, 2).let { it.has("DRIVING GAMES") && it.has("PRECISION TEST 3") })
        assertTrue(title(12, 7, 3).has("SPEED TEST 7"))
        assertTrue(title(12, 1, 1).has("STUNT TEST 1"))
        assertTrue(title(12, 1).has("TEST 1"))
        assertTrue(title(13, 0).has("STUNT CONSTRUCTOR"))
    }

    @Test fun theCarHasTheRoomWhereNothingIsCounted() {
        fun high(v: GamePanelFrame) = drawn(v).shapes.maxOf { it.bottom - it.top }
        assertTrue(high(frame(Field.Scene to 13, Field.Shown to 4)) > 500)
        assertTrue(high(frame(Field.Scene to 12, Field.Shown to 4, Field.Event to 1)) < 400)
        assertTrue(high(frame(*scene, stunts = listOf(stunt(100)))) < 400)
    }

    @Test fun theDrivingGamesCountOtherThings() {
        val tokens = drawn(frame(Field.Event to 1, Field.Scene to 12, Field.Gate to 5, Field.Gates to 12))
        for (text in listOf("TOKENS", "5", "/12")) assertTrue(text, tokens.has(text))
        assertFalse("only a film has signs", tokens.has("STUNT"))
        val gates = drawn(frame(Field.Event to 2, Field.Scene to 12, Field.Gate to 7, Field.Gates to 30, Field.StuntmanPenalty to 4))
        for (text in listOf("GATE", "7", "/30", "PENALTY", "-4''")) assertTrue(text, gates.has(text))
        val laps = arrayOf(Field.Event to 3, Field.Scene to 12, Field.Lap to 1, Field.Laps to 3, Field.Gate to 6, Field.Gates to 8, Field.StuntmanLap to 7500)
        val first = drawn(frame(*laps))
        for (text in listOf("LAP", "1", "/3", "GATE", "6", "/8", "THIS LAP", "00:07:50", "FAST LAP", "--")) assertTrue(text, first.has(text))
        val second = drawn(frame(*laps, Field.BestLap to 90500))
        assertTrue(second.has("01:30:50"))
        assertFalse(second.has("--"))
    }

    @Test fun nothingMovesWhileItCounts() {
        fun places(v: GamePanelFrame) = drawn(v).let { pen -> pen.texts.filter { it.text != "TC" }.map { it.y to it.size } }
        fun of(score: Int, time: Int, speed: Int) = frame(*scene, Field.Score to score, Field.LapTime to time, Field.Speed to speed, stunts = List(8) { stunt(12) })
        assertEquals(places(of(5, 100, 0)), places(of(100, 5999990, 199)))
    }

    @Test fun manyStuntsTakeTwoRows() {
        fun rows(count: Int) = drawn(frame(*scene, stunts = List(count) { stunt(7) })).texts.filter { it.text == "7%" }.map { it.y }.distinct().size
        assertEquals(1, rows(1))
        assertEquals(1, rows(10))
        assertEquals(2, rows(11))
        assertEquals(2, rows(19))
        assertEquals("no more than there is room for", 24, drawn(frame(*scene, stunts = List(30) { stunt(7) })).texts.count { it.text == "7%" })
    }

    @Test fun whatThePageDrawsLeavesTheGamesScreen() {
        assertEquals(setOf(Item.Clock, Item.Speed, Item.Energy, Item.Score, Item.Lap), gauges.draws(Pictures(emptyMap())))
        assertTrue(gauges.stays("letters"))
        assertFalse(gauges.stays("poster"))
    }
}
