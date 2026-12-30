// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class XenosagaGaugesTest {
    private val gauges = PanelGame.Xenosaga.gauges!!()

    private val pictures = Pictures(
        emptyMap(),
        known = mapOf(
            "names" to FloatArray(NAMES * 6).also { all ->
                for ((row, text) in mapOf(
                    7 to "Punch", 8 to "Blaster", 9 to "Sault", 13 to "Knuckle", 14 to "Cracker", 15 to "Kick", 60 to "Blast", 61 to "Ray",
                    PEOPLE to "Ziggy", PEOPLE + 2 to "KOS-MOS", PEOPLE + 3 to "Shion", PEOPLE + 5 to "Ziggurat 8", PEOPLE + 6 to "MOMO", PEOPLE + 7 to "Jr.",
                    FOES to "Goblin", STATES + 2 to "Poison", WEAPONS + 17 to "F GSHOT",
                )) name(all, row * 6, text)
            },
            "places" to FloatArray(2 * 9).also {
                it[0] = 803f
                name(it, 1, "Durandal")
                name(it, 5, "Casino")
                it[9] = 107f
                name(it, 10, "Elsa")
                name(it, 14, "Lab ##1")
            },
        ),
    )

    /** As the emulator's side writes it: three letters to a number, by their place in the picture. */
    private fun name(to: FloatArray, at: Int, text: String) {
        for ((i, c) in text.withIndex()) {
            val code = when (c) {
                in '0'..'9' -> c - '0' + 1
                in 'A'..'Z' -> c - 'A' + 11
                in 'a'..'z' -> c - 'a' + 37
                '.' -> 147
                '#' -> 191
                '-' -> 195
                else -> 0
            }
            to[at + i / 3] += (code shl i % 3 * 8).toFloat()
        }
    }

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also {
        for ((f, v) in listOf(Field.Money to 12345, Field.Area to 803, Field.Selected to -1) + values) it.values[f.ordinal] = v
    }
    private fun GamePanelFrame.put(at: Int, vararg values: Int) = also { for ((i, v) in values.withIndex()) it.values[Field.Points.ordinal + at + i] = v }
    private fun GamePanelFrame.member(i: Int, who: Int, health: Int = 975, state: Int = 0) = also {
        it.values[Field.Members.ordinal] = i + 1
        it.put(i * 8, who or (43 shl 8) or (4 shl 16) or (2 shl 20) or (who shl 24) or (if (i < 3) 1 shl 31 else 0), health or (1209 shl 16), 88 or (99 shl 16), 17500 + who, 276188, 1111 or (2222 shl 16), 3333 or (50 shl 16), state)
        it.put(48 + i * 2, 0, 0x10000000)
    }
    private fun fight() = frame(Field.InFight to 1, Field.Selected to 0).member(0, 3).member(1, 2).also { it.put(48, *IntArray(4)) }

    private fun drawn(v: GamePanelFrame): NotingPen = NotingPen(896f, pictures).also { it.page(gauges, v) }
    private fun texts(v: GamePanelFrame) = drawn(v).texts.map { it.text }

    @Test fun lastTechSharesAWordWithTheFlags() {
        val data = XenosagaFrame(frame().put(59, 0x1abc80ff))
        assertTrue(data.usual(5))
        assertEquals(0xabc, data.techKinds(5))
        assertEquals(0xff, data.tech(5, 4))
        assertEquals(0x80, data.tech(5, 5))
    }

    @Test fun itNamesThePlaceAndHasTheMoney() {
        val now = texts(frame().member(0, 3))
        assertTrue("$now", listOf("Durandal", "Casino", "12345 G").all { it in now })
        assertTrue("Lab #1" in texts(frame(Field.Area to 107).member(0, 3)))
        assertFalse("Durandal" in texts(frame(Field.Area to 36).member(0, 3)))
    }

    @Test fun itHasTheValuesOfEveryone() {
        val now = texts(frame().member(0, 3).member(1, 2).member(2, 7).member(3, 6, 400))
        assertTrue("$now", listOf("Shion", "KOS-MOS", "Jr.", "MOMO", "975", "400", "/1209", "88", "/99", "43", "17503", "17502", "276188", "1111", "2222", "3333").all { it in now })
        assertFalse("he does not fight, and a tap shows the rest", "17506" in now)
    }

    @Test fun aTapShowsTheAttacksOfOne() {
        val v = frame().member(0, 3).member(1, 2).member(2, 7).member(3, 5)
        v.put(50, 60 shl 16, 61 or 0x10000000)
        assertFalse("Punch" in texts(v))
        assertTrue(drawn(v).tapOn("KOS-MOS"))
        val now = texts(v)
        assertTrue("$now", listOf("Punch", "Blaster", "Sault", "Blast", "Ray", "17502").all { it in now })
        assertFalse("$now", "Knuckle" in now || "17503" in now)
        assertTrue(drawn(v).tapOn("Punch"))
        assertFalse("Punch" in texts(v))

        drawn(v).tapOn("Ziggurat 8")
        assertTrue("one of those below", "17505" in texts(v))
        drawn(v).tapOn("Durandal")
        assertTrue("the name of the place is no button", "17505" in texts(v))
        gauges.sample(frame().member(0, 3), 0)
        gauges.sample(v, 1)
        assertTrue("somebody has left the party", "17503" in texts(v))
    }

    @Test fun someoneAloneHasTheAttacksBeside() {
        val v = frame().member(0, 3)
        assertTrue("Knuckle" in texts(v))
        assertFalse(drawn(v).tap(600f, 400f, false))
        v.put(49, 0)
        assertFalse("not the usual ones", "Knuckle" in texts(v))
    }

    @Test fun aFightHasTheGaugesOfTheThree() {
        val v = fight().member(2, 7, 0, state = STATES + 2 or (3 shl 16)).put(48, *IntArray(6))
        val now = texts(v)
        assertTrue("$now", listOf("Shion", "KOS-MOS", "Jr.", "975", "0", "/1209", "2", "Poison").all { it in now })
        assertFalse("$now", "17503" in now || "12345 G" in now)
        assertEquals("six arrows for each", 18, drawn(v).shapes.count { it.bottom - it.top == 26f })
    }

    @Test fun itHasTheAttacksOfTheOneWhoseTurnItIs() {
        val v = fight().put(60, 13 or (14 shl 8) or (15 shl 16), 60 shl 24)
        val now = texts(v)
        assertTrue("$now", listOf("Knuckle", "Cracker", "Kick", "Blast").all { it in now })
        assertFalse("F GSHOT" in now)
        v.put(63, WEAPONS + 17 or (13 shl 16))
        assertTrue("F GSHOT" in texts(v) && "12" in texts(v))
        v.put(63, WEAPONS + 17)
        assertTrue("F GSHOT" in texts(v) && "12" !in texts(v))
        v.values[Field.Selected.ordinal] = -1
        assertFalse("nobody has had a turn", "Knuckle" in texts(v))
        v.values[Field.Selected.ordinal] = 0
        gauges.sample(v, 0)
        v.values[Field.Selected.ordinal] = -1
        gauges.sample(v, 1)
        v.put(60, 0, 0, 0)
        assertTrue("they stay while an enemy acts", "Knuckle" in texts(v))
        gauges.sample(frame().member(0, 3), 2)
        gauges.sample(v, 3)
        assertFalse("another fight", "Knuckle" in texts(v))
    }

    @Test fun itSaysOfTheTargetWhatTheGameSays() {
        val v = fight().put(50, FOES or (1 shl 16), 603)
        assertTrue("Goblin" in texts(v) && "603" in texts(v))
        v.put(51, -1)
        assertTrue("????" in texts(v) && "603" !in texts(v))
        v.put(50, 0)
        assertFalse("????" in texts(v))
    }

    @Test fun aMachineHasThreeWeapons() {
        val v = fight().put(60, WEAPONS + 17 or (13 shl 16), 0, WEAPONS + 17).put(63, -1)
        assertEquals("one with rounds, none, and one that needs none", 2, texts(v).count { it == "F GSHOT" })
        assertEquals(1, texts(v).count { it == "12" })
        v.put(60, 0, 0, 0)
        assertFalse("F GSHOT" in texts(v))
    }

    @Test fun anEnemyTurnKeepsThePilotsNameAndWeaponsWhenTheFrameIsReused() {
        val v = fight().put(60, WEAPONS + 17 or (13 shl 16), 0, WEAPONS + 17, -1)
        gauges.sample(v, 0)
        v.member(0, 5).put(48, 0, 0).put(60, 0, 0, 0, 0)
        v.values[Field.Selected.ordinal] = -1
        gauges.sample(v, 1)
        val now = texts(v)
        assertTrue("Shion" in now && "Ziggurat 8" in now)
        assertEquals(2, now.count { it == "F GSHOT" })
        assertEquals(1, now.count { it == "12" })
    }

    @Test fun healthIsRedBelowAFifth() {
        assertTrue(healthIsLow(0, 400) && healthIsLow(79, 400) && healthIsLow(79, 404))
        assertFalse(healthIsLow(80, 400) || healthIsLow(80, 404) || healthIsLow(400, 400))
    }

    @Test fun theEventSlotSaysWhatThisTurnBrings() {
        for ((i, letter) in listOf("", "C", "B", "P").withIndex()) {
            val now = texts(fight().put(49, i + 1 shl 8))
            assertEquals("$now", listOf(letter).filter { it != "" }, now.filter { it in listOf("C", "B", "P") })
        }
    }

    @Test fun aFightClosesWhatWasOpen() {
        val v = frame().member(0, 3).member(1, 2)
        gauges.sample(v, 0)
        drawn(v).tapOn("KOS-MOS")
        assertTrue("Punch" in texts(v))
        gauges.sample(fight(), 1)
        gauges.sample(v, 2)
        assertFalse("Punch" in texts(v))
    }

    @Test fun withoutThePicturesTheGameKeepsItsGauges() {
        assertEquals(emptySet<Item>(), with(gauges) { draws(pictures) })
    }

    private companion object {
        const val PEOPLE = 98
        const val FOES = 131
        const val STATES = 265
        const val WEAPONS = 330
        const val NAMES = 622
    }
}
