// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.i18n.I18n
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import kotlin.math.abs

class MidnightClubGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }
    private fun GamePanelFrame.put(point: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + point) }
    private fun GamePanelFrame.put(point: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + point + i / 4] += c.code shl i % 4 * 8 }
    }

    /** What the reader gives as numbers: places of the city and of a course. */
    private val places = floatArrayOf(0f, 0f, 0f, 0f, 900f, 0f, 0f, 0f, 0f, 900f, 2f, 1f, 0f, 1900f, 2f, 0f, 50f, 50f, 3f, 0f, 9f, 9f, 4f, 0f, 7f, 7f, 5f, 0f)
    private fun course(vararg places: Pair<Int, Int>) =
        places.flatMapIndexed { i, (east, north) -> listOf(east.toFloat(), north.toFloat(), if (i == places.size - 1) 1f else 0f, 0f) }.toFloatArray()

    private fun drawn(v: GamePanelFrame, vararg images: Pair<String, FloatArray>, gauges: MidnightClubGauges = MidnightClubGauges(), height: Float = 896f) =
        NotingPen(height, Pictures(emptyMap(), known = mapOf(*images))).also { it.page(gauges, v) }

    private val driving = arrayOf(
        Field.Speed to 107, Field.Dial to 200, Field.Miles to 1, Field.Gear to 4, Field.Revs to 4927, Field.RedLine to 5100, Field.DialEnd to 6000,
        Field.Condition to 100, Field.Magazine to 3, Field.Clip to 2, Field.Money to -1, Field.Scene to 3, Field.Event to 1,
        Field.LapTime to -1, Field.LastLap to -1, Field.TimeLeft to -1,
    )
    private val race = arrayOf(*driving, Field.Event to 7, Field.Shown to 7, Field.Rank to 3, Field.Cars to 6, Field.Lap to 1, Field.Laps to 2,
        Field.LapTime to 83_450, Field.LastLap to 21_310, Field.Gate to 2, Field.Gates to 5)

    private fun board(v: GamePanelFrame) = v.put(28, "Reizo").put(34, "tigg").put(38, Int.MIN_VALUE, 1).put(40, "Lex")
        .put(46, "Brixs").also { it.values[Field.Board.ordinal] = 4 }

    private fun has(pen: NotingPen, vararg texts: String) = texts.forEach { assertTrue("$it in ${pen.texts}", pen.has(it)) }
    private fun hasNot(pen: NotingPen, vararg texts: String) = texts.forEach { assertFalse(it, pen.has(it)) }

    @Test fun theCityHasWhatWaitsThere() {
        val pen = drawn(frame(*driving, Field.Money to 123_456), "places" to places)
        has(pen, "DETROIT", "CASH", "123,456", "CITY RACES", "2", "CLUB RACES", "GARAGE", "1", "TOURNAMENTS", "MOVERS", "107", "MPH", "NITROUS", "SLIPSTREAM")
        hasNot(pen, "RACERS", "TIME", "LAP", "POLICE", "AGRO")
        hasNot(drawn(frame(*driving)), "CASH", "CITY RACES")
        has(drawn(frame(*driving, Field.Scene to 1)), "SAN DIEGO")
        has(drawn(frame(*driving, Field.Scene to 2, Field.Miles to 0)), "ATLANTA", "KM/H")
    }

    @Test fun whatIsNearTurnsWithTheCarAndTheCourseStandsStill() {
        val gauges = MidnightClubGauges()
        // A policeman to the north-east of the car, who goes to the west.
        fun page(turned: Int) = drawn(
            frame(*driving, Field.Turned to turned, Field.Facing to 40, Field.Nearby to 1).also {
                it.values[Field.Points.ordinal] = (300 shl 16) or 500
                it.values[Field.Points.ordinal + 1] = RoadMark.Police.ordinal
                it.values[Field.Points.ordinal + RoadSign.HEADING_AT] = 270
            }, "places" to places, "course" to course(500 to 500, 800 to -300), gauges = gauges,
        )
        assertEquals("the city, he and the policeman", listOf(0f, 40f, 270f), page(-300).turns.sorted())
        assertEquals(page(0).shapes.toString(), page(-900).shapes.toString())
        assertTrue(page(0).tap(200f, 500f, false))
        assertEquals(listOf(-30f, 10f, 240f), page(-300).turns.sorted())
        assertTrue("the places, the checkpoints and the policeman", movedAroundTheMiddle(::page) >= 5)
    }

    @Test fun aRaceWithLapsHasBothTimesAndTheTable() {
        val pen = drawn(board(frame(*race)))
        has(pen, "3", "/6", "LAP", "1/2", "LAP TIME", "0:21:31", "TIME", "1:23:45", "REIZO", "TIGG", "LEX", "BRIXS")
        hasNot(pen, "CHECKPOINT", "DETROIT", "TIME LEFT")
    }

    @Test fun aloneOnAClosedCourseHeHasATimeToBeat() {
        val v = frame(*race, Field.Shown to 6, Field.Event to 21, Field.Lap to 3, Field.Laps to 3, Field.GoldTime to 24_374).put(28, 23_500, 25_010, 4_120)
        val pen = drawn(v)
        has(pen, "LAP", "3/3", "TARGET", "0:24:37", "LAP 1", "0:23:50", "LAP 2", "0:25:01", "LAP 3", "0:04:12")
        hasNot(pen, "LAP TIME", "TIME", "LAP 4")
    }

    @Test fun aRaceWithoutLapsCountsItsCheckpoints() {
        val pen = drawn(board(frame(*race, Field.Shown to 5, Field.Event to 4)))
        has(pen, "CHECKPOINT", "2/5", "TIME", "1:23:45")
        hasNot(pen, "LAP", "LAP TIME")
        has(drawn(frame(*race, Field.Shown to 4, Field.Event to 18, Field.TimeLeft to 9_870)), "TIME LEFT", "0:09:87")
        has(drawn(frame(*race, Field.Shown to 4, Field.Event to 4, Field.LapTime to -1)), "-:--:--")
    }

    @Test fun thePoliceAreInTheCityAndInARace() {
        val chase = arrayOf(Field.Chase to 1, Field.Police to 4)
        has(drawn(frame(*driving, *chase), "places" to places), "POLICE", "4", "DETROIT")
        has(drawn(board(frame(*race, *chase))), "POLICE", "4", "REIZO")
    }

    @Test fun theGaugesSayWhatTheCarHas() {
        fun special(kind: Int, vararg more: Pair<Field, Int>) = drawn(frame(*driving, Field.Style to kind, *more))
        has(special(1), "ZONE")
        has(special(2), "AGRO")
        has(special(3), "ROAR")
        has(drawn(frame(*driving, Field.Turbo to 1, Field.Boost to 500)), "BURNOUT")
        hasNot(drawn(frame(*driving, Field.Magazine to 0)), "NITROUS")
        // How much of a row is lit, from the boxes that lie on others.
        fun lit(pen: NotingPen) = pen.shapes.filterIndexed { i, a -> pen.shapes.take(i).any { it.left == a.left && it.top == a.top && it.bottom == a.bottom && a.left > 1000f } }
            .sumOf { (it.right - it.left).toDouble() }.toFloat()
        val none = lit(special(2, Field.Clip to 0))
        val part = (468f - 232f + 6f) / 5 - 6f
        assertEquals(2.5f * part, lit(special(2, Field.Clip to 0, Field.Special to 2, Field.Adrenaline to 500)) - none, .1f)
        assertEquals(1.25f * part, lit(special(2, Field.Clip to 0, Field.Special to 1, Field.Adrenaline to 500, Field.Raging to 251)) - none, .1f)
    }

    /** The marks of a course, each a disc on a black one. */
    private fun marks(v: GamePanelFrame, course: FloatArray, height: Float = 896f): Int {
        fun discs(vararg images: Pair<String, FloatArray>) = drawn(v, *images, height = height).shapes.count { abs(it.right - it.left - it.bottom + it.top) < .01f && it.right < 770f }
        return (discs("course" to course) - discs()) / 2
    }

    @Test fun theCourseHasOnlyWhatTheGameShowsOrWhereHeHasBeen() {
        val course = course(0 to 0, 5000 to 9000, -9000 to 2000, 100 to -8000, 700 to 700)
        assertEquals("he goes to the third", 4, marks(frame(*race), course))
        assertEquals(2, marks(frame(*race, Field.Gate to 0), course))
        assertEquals("all of them have been there in the first lap", 5, marks(frame(*race, Field.Gate to 0, Field.Lap to 2), course))
        assertEquals("the game shows all", 5, marks(frame(*race, Field.Gate to 0, Field.Event to 4), course))
        assertEquals(5, marks(frame(*race, Field.Gate to 0, Field.Event to 18, Field.Shown to 4), course))
    }

    @Test fun theViewOfARaceStaysWhileTheyDrive() {
        val course = course(0 to 0, 5000 to 9000, -9000 to 2000)
        fun places(vararg values: Pair<Field, Int>, gauges: MidnightClubGauges = MidnightClubGauges()) =
            drawn(frame(*race, Field.Event to 4, *values), "course" to course, gauges = gauges).shapes.filter { it.right < 770f && it.right - it.left < 60f }.map { it.toString() }
        assertEquals(places(), places(Field.East to 9000, Field.North to -20000))
        val near = MidnightClubGauges()
        assertTrue(near.tapped(frame(*race), 300f, 400f))
        assertFalse("near him it goes with him", places(gauges = near) == places(Field.East to 3000, gauges = near))
        assertTrue(near.tapped(frame(*race), 300f, 400f))
        assertEquals(places(), places(gauges = near))
        assertFalse("on the dial", near.tapped(frame(*race), 1000f, 700f))
    }

    @Test fun withoutAMapItSaysSo() {
        has(drawn(frame(*driving, Field.Scene to 0)), "NO MAP")
        hasNot(drawn(frame(*driving)), "NO MAP")
        has(drawn(frame(*driving)), I18n.get("secondScreen.gauges.tapZoom"))
    }

    @Test fun whatThePageLacksStaysOnTheGamesScreen() {
        fun draws(vararg names: String) = MidnightClubGauges().draws(Pictures(emptyMap(), known = names.associateWith { FloatArray(0) }))
        val always = setOf(Item.Health, Item.Rank, Item.Lap, Item.Times)
        assertEquals(always, draws())
        assertEquals(always + Item.Map, draws("city", "speedometer"))
        assertEquals(always + Item.Speed, draws("speedometer", "tachometer"))
    }

    @Test fun theReaderHasThePicturesWhereThePageLoadsThemAgain() {
        val path = "panels/MidnightClub3/MidnightClub3.cpp"
        val reader = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        val drawn = Regex("Drawn\\(([^,]+),").findAll(reader.substringAfter("Texture TEXTURES[] =").substringBefore("};")).map { it.groupValues[1] }.toList()
        val names = drawn.map { name ->
            if (name.startsWith("\"")) name.trim('"')
            else if (name.endsWith(".name")) reader.substringAfter(" ${name.removeSuffix(".name")} = {\"").substringBefore('"')
            else reader.substringAfter(" $name[] = \"").substringBefore('"')
        }
        val gauges = MidnightClubGauges()
        val again = names.filterIndexed { i, _ -> gauges.changing shr 1 + i and 1 != 0 }
        assertEquals(listOf("places", "course", "city", "speedometer", "tachometer"), again)
        assertEquals(listOf("signs", "letters", "digits"), names.filter(gauges::stays))
        assertEquals(78, gauges.painted(frame(Field.Painted to 78)))
    }
}
