// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class RoadMapTest {
    /** Notes where the middle of the map is, how large one of its parts is, and where and how large the player's arrow and the marks are. */
    private class Noting : RoadMap(0) {
        var view: MapView? = null
        val x get() = at(0f, 0f).first
        val y get() = at(0f, 0f).second
        val k get() = view!!.k
        var larger = 0f
        var arrow = 0f to 0f
        var arrowTurn = 0f
        val marks = ArrayList<Triple<Float, Float, Float>>()
        val headings = ArrayList<Float>()

        override fun waits(sign: RoadSign) = false
        override fun Pen.under(view: MapView, larger: Float) {
            this@Noting.view = view
            this@Noting.larger = larger
            marks.clear()
        }
        override fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float, degrees: Float) {
            marks += Triple(x, y, radius)
            headings += degrees
        }
        override fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) {
            arrow = x to y
            arrowTurn = degrees
        }

        /** Where a place of the map is on the page. */
        fun at(east: Float, north: Float) = view!!.across(east, north) to view!!.down(east, north)
    }

    private val roads = Noting()
    private val course = floatArrayOf(5000f, 9000f, 90f, 1f, 4000f, 8000f, 6000f, 9000f, 6000f, 9000f, 9000f, 12_000f)
    private val passed = course.copyOf().also { it[2] = -1f; it[3] = 0f }

    private fun draw(numbers: FloatArray?, vararg values: Pair<Field, Int>, w: Float = WIDTH, h: Float = HEIGHT): NotingPen {
        val v = GamePanelFrame().also { for ((f, value) in values) it.values[f.ordinal] = value }
        val pen = NotingPen(GamePanelFit.HEIGHT, Pictures(emptyMap(), known = if (numbers == null) emptyMap() else mapOf("course" to numbers)))
        with(roads) { pen.views(v, List(v[Field.Nearby]) { RoadSign(v, it) }, LEFT, TOP, w, h, NEAR) }
        return pen
    }

    private fun assertCity() {
        assertEquals(WIDTH, roads.k * RoadSign.MAP, .1f)
        assertEquals(LEFT + WIDTH / 2, roads.x, .1f)
    }

    private fun assertAt(x: Float, y: Float, place: Pair<Float, Float>) = assertAt("", x, y, place)
    private fun assertAt(what: String, x: Float, y: Float, place: Pair<Float, Float>) {
        assertEquals(what, x, place.first, .5f)
        assertEquals(what, y, place.second, .5f)
    }

    @Test fun aRaceStartsWithItsWholeCourse() {
        for ((w, h) in listOf(WIDTH to HEIGHT, WIDTH to 1000f, 1000f to 500f)) {
            draw(course, w = w, h = h)
            val (left, top) = roads.at(4000f, 12_000f)
            val (right, bottom) = roads.at(9000f, 8000f)
            assertAt(LEFT + w / 2, TOP + h / 2, (left + right) / 2 to (top + bottom) / 2)
            // As large as it can be: one of the two margins is just as wide as it must be.
            assertEquals(60f, minOf(left - LEFT, top - TOP), .5f)
        }
    }

    @Test fun theViewOfTheCourseDoesNotMoveWithTheCars() {
        draw(course, Field.East to 4000, Field.North to 8000)
        val before = Triple(roads.x, roads.y, roads.k)
        assertAt(roads.arrow.first, roads.arrow.second, roads.at(4000f, 8000f))
        draw(course, Field.East to 9000, Field.North to 12_000, Field.Chase to 1)
        assertEquals(before, Triple(roads.x, roads.y, roads.k))
        // One who has left the course stays on the page.
        draw(course, Field.East to -20_000, Field.North to 10_000)
        assertEquals(before, Triple(roads.x, roads.y, roads.k))
        assertAt(LEFT + 40, TOP + HEIGHT / 2, roads.arrow)
    }

    @Test fun marksKeepTheirSizeWhateverTheCourse() {
        fun mark(numbers: FloatArray): Pair<Float, Float> {
            draw(numbers, Field.Nearby to 1)
            return roads.larger to roads.marks.single().third
        }
        val small = mark(course)
        val scale = roads.k
        assertEquals(small, mark(floatArrayOf(0f, 0f, 0f, 1f, -20_000f, -20_000f, 20_000f, 20_000f)))
        assertTrue(roads.k < scale / 5)
    }

    @Test fun theCourseIsNotKnownBeforeItsFinish() {
        draw(null)
        assertCity()
        draw(floatArrayOf(0f, 0f, -1f, 0f))
        assertCity()
        draw(passed)
        assertCity()
        draw(course)
        val scale = roads.k
        assertTrue(scale * RoadSign.MAP > WIDTH * 2)
        // The finish is gone when he is past it, and the course stays until its roads go too or are others.
        draw(passed.copyOf())
        assertEquals(scale, roads.k, 0f)
        draw(passed.copyOf().also { it[4] = 3000f })
        assertCity()
    }

    @Test fun aTapGoesOnToWhatIsNearAndBack() {
        draw(course, Field.East to 5000, Field.North to 9000)
        val whole = roads.k
        roads.turn()
        draw(course, Field.East to 5000, Field.North to 9000)
        assertTrue("nearer than the course", roads.k >= whole * 2)
        assertAt(LEFT + WIDTH / 2, TOP + HEIGHT / 2, roads.arrow)
        roads.turn()
        draw(course, Field.East to 5000, Field.North to 9000)
        assertEquals(whole, roads.k, 0f)

        // A long course is not much larger than the city, and what is near has its usual size.
        val long = floatArrayOf(0f, 0f, 0f, 1f, -20_000f, -20_000f, 20_000f, 20_000f)
        draw(long)
        roads.turn()
        draw(long)
        assertEquals(NEAR, roads.k * RoadSign.MAP, .1f)
    }

    @Test fun aChaseStartsWithWhatIsNear() {
        draw(null, Field.Chase to 1)
        assertEquals(NEAR, roads.k * RoadSign.MAP, .1f)
        roads.turn()
        draw(null, Field.Chase to 1)
        assertCity()
        // What he has chosen for a chase is nothing for the city, and it is there again in the next one.
        draw(null)
        assertCity()
        roads.turn()
        draw(null)
        assertEquals(NEAR, roads.k * RoadSign.MAP, .1f)
        draw(null, Field.Chase to 2)
        assertCity()
    }

    @Test fun whatIsNearTurnsAsTheGameTurnsItsMap() {
        roads.turn()
        draw(null, Field.East to 5000, Field.North to 9000, Field.Turned to -900, Field.Facing to 100)
        assertAt(LEFT + WIDTH / 2, TOP + HEIGHT / 2, roads.arrow)
        assertEquals("against the east, which is on top", 10f, roads.arrowTurn, .01f)
        val k = NEAR / RoadSign.MAP
        assertAt(LEFT + WIDTH / 2, TOP + HEIGHT / 2 - 3000 * k, roads.at(8000f, 9000f))
        assertAt(LEFT + WIDTH / 2 - 3000 * k, TOP + HEIGHT / 2, roads.at(5000f, 12_000f))
        // The game does not say, and then it has the north on top again.
        draw(null, Field.Turned to MapTurn.KEEPS)
        assertEquals(-90f, roads.view!!.turn, 0f)
        draw(null, Field.Turned to 0)
        assertEquals(0f, roads.view!!.turn, 0f)
    }

    @Test fun theStreetsTurnAndTheMarksStayUpright() {
        roads.turn()
        val v = GamePanelFrame().also {
            it.values[Field.Turned.ordinal] = -300
            it.values[Field.Nearby.ordinal] = 2
            it.values[Field.Points.ordinal + RoadSign.HEADING_AT] = 50
            it.values[Field.Points.ordinal + RoadSign.HEADING_AT + 1] = -1
        }
        val pen = NotingPen(GamePanelFit.HEIGHT)
        roads.headings.clear()
        with(roads) { pen.views(v, List(2) { RoadSign(v, it) }, LEFT, TOP, WIDTH, HEIGHT, NEAR) }
        assertEquals(listOf(-30f), pen.turns)
        assertEquals("the second one does not say where it heads", listOf(20f, 0f), roads.headings)
    }

    @Test fun northIsAtTheEdgeOfWhatIsNear() {
        fun north(turned: Int, goal: Boolean = false): Pair<Float, Float>? {
            val v = GamePanelFrame().also {
                it.values[Field.Turned.ordinal] = turned
                it.values[Field.Nearby.ordinal] = 1
                it.values[Field.Points.ordinal + 1] = if (goal) 0x40 else 0
            }
            val pen = NotingPen(GamePanelFit.HEIGHT)
            with(roads) { pen.views(v, listOf(RoadSign(v, 0)), LEFT, TOP, WIDTH, HEIGHT, NEAR) }
            return pen.texts.singleOrNull { it.text == "N" }?.let { (it.left + it.right) / 2 to it.y - it.size * .35f }
        }
        assertEquals("not on the whole city", null, north(0))
        roads.turn()
        assertAt(LEFT + WIDTH / 2, TOP + 34, north(0)!!)
        assertAt("below the name of the goal", LEFT + WIDTH / 2, TOP + 34 + 82, north(0, goal = true)!!)
        assertAt(LEFT + 34, TOP + HEIGHT / 2, north(-900)!!)
        assertAt(LEFT + WIDTH - 34, TOP + HEIGHT / 2, north(900)!!)
        assertAt("above the words at the bottom", LEFT + WIDTH / 2, TOP + HEIGHT - 34 - 82, north(1800)!!)
        assertAt("in a corner, by the nearer edge", LEFT + 34, TOP + HEIGHT / 2 - (WIDTH / 2 - 34), north(-450)!!)
    }

    @Test fun theWholeCityAndTheWholeCourseStandStill() {
        for (numbers in listOf(null, course)) {
            draw(numbers, Field.East to 5000, Field.North to 9000, Field.Turned to -900, Field.Facing to 100)
            assertEquals(0f, roads.view!!.turn, 0f)
            assertEquals("he turns on it", 100f, roads.arrowTurn, 0f)
            assertAt(roads.arrow.first, roads.arrow.second, roads.at(5000f, 9000f))
        }
    }

    @Test fun heStaysInTheMiddleAtTheEdgeOfTheMap() {
        roads.turn()
        draw(null, Field.East to 25_500, Field.North to -25_500, Field.Turned to -450)
        assertAt(LEFT + WIDTH / 2, TOP + HEIGHT / 2, roads.arrow)
        assertAt(LEFT + WIDTH / 2, TOP + HEIGHT / 2, roads.at(25_500f, -25_500f))
    }

    @Test fun aCourseWithoutARoadIsNone() {
        assertNull(RoadCourse.of(null))
        assertNull(RoadCourse.of(floatArrayOf(1f, 2f, 3f, 1f)))
        assertEquals(RoadCourse(4000f, 8000f, 9000f, 12_000f), RoadCourse.of(course))
        // A straight one from north to south has no width.
        val straight = RoadCourse.of(floatArrayOf(0f, 0f, 0f, 1f, 100f, -5000f, 100f, 5000f))!!
        assertTrue(abs(straight.size(WIDTH, HEIGHT) / RoadSign.MAP * 10_000 - (HEIGHT - 120)) < .5f)
    }

    private companion object {
        const val LEFT = 24f
        const val TOP = 100f
        const val WIDTH = 700f
        const val HEIGHT = 780f
        const val NEAR = 1820f
    }
}
