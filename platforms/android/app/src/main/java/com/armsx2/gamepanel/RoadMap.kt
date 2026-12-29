// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.INK
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

/** The part of the map that the course of a race takes, in the map's own parts from its middle. */
internal data class RoadCourse(val west: Float, val south: Float, val east: Float, val north: Float) {
    /** How large the whole map is when the course fills a box, but for a margin that the marks and the hint below have room in. */
    fun size(w: Float, h: Float) =
        RoadSign.MAP * min((w - 2 * MARGIN) / (east - west).coerceAtLeast(1f), (h - 2 * MARGIN) / (north - south).coerceAtLeast(1f))

    companion object {
        private const val MARGIN = 60f

        /** From the numbers "course": a row for the finish, and then one for each road with its two ends. Null without a road. */
        fun of(rows: FloatArray?): RoadCourse? {
            if (rows == null || rows.size < 8) return null
            val east = (4 until rows.size step 2).map { rows[it] }
            val north = (5 until rows.size step 2).map { rows[it] }
            return RoadCourse(east.min(), north.min(), east.max(), north.max())
        }
    }
}

/**
 * The map of a Need for Speed game, with the player, the way to his goal and what the game marks on its own. In a race with a course
 * [veil] lies over the city, so that its streets are faint behind it.
 */
internal open class RoadMap(private val accent: Int, private val veil: Int = 0) {
    /** What suits the moment: in a race the whole course, in a chase what is near him, and otherwise the whole city. */
    private enum class First { City, Course, Near }

    private var first = First.City

    /** The first views that a tap has changed for the other one. Each stays changed until he taps in it again. */
    private val changed = HashSet<First>()

    private var known: FloatArray? = null
    private var course: RoadCourse? = null
    val hasCourse get() = course != null

    private val turn = MapTurn()

    /**
     * Looks for the course of the race he is in among the pictures, in the numbers "course". It is whole as soon as they have the
     * finish. That one goes when he is past it, but the map must not jump then, so the course stays for as long as its roads do.
     */
    fun findCourse(pictures: Pictures) {
        val rows = pictures.numbers("course")
        if (rows === known) return
        val now = RoadCourse.of(rows)
        course = if (now == course || rows != null && rows[3] > 0) now else null
        known = rows
    }

    /** Goes on to the other view: from the whole course or city to what is near him, or from that to the whole city, and back. */
    fun turn() {
        if (!changed.remove(first)) changed += first
    }

    /** The map in the view that suits the moment or in the other one. The whole map has the size [near] where only a part around him is shown. */
    fun Pen.views(v: GamePanelFrame, signs: List<RoadSign>, left: Float, top: Float, w: Float, h: Float, near: Float) {
        findCourse(pictures)
        val course = course
        first = if (course != null) First.Course else if (v[Field.Chase] != 0) First.Near else First.City
        val whole = course?.size(w, h)?.coerceAtLeast(w) ?: w
        when {
            (first == First.Near) != (first in changed) -> map(v, signs, left, top, w, h, if (course != null) max(near, whole * 2) else near, 1.45f, 1.35f)
            course != null -> map(v, signs, left, top, w, h, whole, 1.2f, around = course)
            else -> map(v, signs, left, top, w, h, whole, 1f)
        }
    }

    /** Whether a mark beyond the map waits at its edge, in its direction. */
    protected open fun waits(sign: RoadSign): Boolean = true

    /**
     * Draws the part of it around the player that fits into a box, turned as the game turns its own small map. The whole map and the part
     * with the course [around] in its middle stand still, with the north on top, and there he moves. [size] is that of the whole map,
     * and [larger] how much larger than usual the marks are.
     */
    fun Pen.map(
        v: GamePanelFrame, signs: List<RoadSign>, left: Float, top: Float, w: Float, h: Float, size: Float, larger: Float, arrow: Float = larger,
        around: RoadCourse? = null,
    ) {
        canvas.save()
        path.rewind()
        path.moveTo(left, top)
        path.lineTo(left + w, top)
        path.lineTo(left + w, top + h)
        path.lineTo(left, top + h)
        path.close()
        canvas.clipPath(path)
        val middleX = left + w / 2
        val middleY = top + h / 2
        val k = size / RoadSign.MAP
        turn.sample(v)
        val turns = around == null && size > max(w, h)
        val view = if (turns) {
            MapView(middleX, middleY, v[Field.East].toFloat(), v[Field.North].toFloat(), k, turn.degrees)
        } else {
            // Nothing beyond the map's own edges.
            val roomX = ((size - w) / 2 / k).coerceAtLeast(0f)
            val roomY = ((size - h) / 2 / k).coerceAtLeast(0f)
            val east = around?.run { (west + east) / 2 } ?: v[Field.East].toFloat().coerceIn(-roomX, roomX)
            val north = around?.run { (south + north) / 2 } ?: v[Field.North].toFloat().coerceIn(-roomY, roomY)
            MapView(middleX, middleY, east, north, k, 0f)
        }
        rotated(view.turn, middleX, middleY) {
            val x = middleX - view.east * k
            val y = middleY + view.north * k
            if (!picture("city", x - size / 2, y - size / 2, size, size)) {
                for (i in -8..8) {
                    line(x + i * size / 16, y - size / 2, x + i * size / 16, y + size / 2, RULE)
                    line(x - size / 2, y + i * size / 16, x + size / 2, y + i * size / 16, RULE)
                }
            }
        }
        if (course != null && veil != 0) {
            fill(veil)
            canvas.drawRect(left, top, left + w, top + h, paint)
        }
        under(view, larger)
        val route = v[Field.Route]
        if (route > 1) {
            path.rewind()
            for (i in 0 until route) {
                val px = view.across(v.pointX(RoadSign.ROUTE_AT + i), v.pointY(RoadSign.ROUTE_AT + i))
                val py = view.down(v.pointX(RoadSign.ROUTE_AT + i), v.pointY(RoadSign.ROUTE_AT + i))
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            for ((color, width) in listOf(Pen.BLACK to 15f, GOAL to 9f)) {
                stroke(color, width)
                paint.strokeJoin = Paint.Join.ROUND
                canvas.drawPath(path, paint)
            }
        }
        // Clear of the plates that the pages have on their maps: where he drives to at the top, the tap and the heat at the bottom.
        if (turns) northAtEdge(view, w, h, above = if (signs.any { it.goal }) PLATE else 0f, below = PLATE)
        // Beyond the view of the course he waits at its edge.
        val edge = if (around != null) 40f else -size
        val playerX = view.across(v[Field.East], v[Field.North]).coerceIn(left + edge, left + w - edge)
        val playerY = view.down(v[Field.East], v[Field.North]).coerceIn(top + edge, top + h - edge)
        // The first ones go on top, and the other cars over the player's own, whose arrow is larger than they are.
        for (sign in signs.asReversed().filter { !it.kind.car } + null + signs.filter { it.kind.car }) {
            if (sign == null) {
                enlarged(arrow, playerX, playerY) { arrow(playerX, playerY, v[Field.Facing] + view.turn, accent) }
                continue
            }
            val dx = view.right(sign.east, sign.north)
            val dy = view.below(sign.east, sign.north)
            val room = min((w / 2 - 26f) / abs(dx).coerceAtLeast(1f), (h / 2 - 26f) / abs(dy).coerceAtLeast(1f))
            val reach = if (waits(sign)) min(1f, room) else 1f
            enlarged(larger, middleX + dx * reach, middleY + dy * reach) {
                val degrees = if (sign.heading >= 0) sign.heading + view.turn else 0f
                mark(sign, middleX + dx * reach, middleY + dy * reach, if (sign.goal) 16f else if (sign.kind.car) 10f else 13f, degrees)
                if (sign.goal) {
                    stroke(GOAL, 5f)
                    canvas.drawCircle(middleX + dx * reach, middleY + dy * reach, 26f, paint)
                }
            }
        }
        canvas.restore()
    }

    /** What stays in its place on the map, below everything else. */
    protected open fun Pen.under(view: MapView, larger: Float) {}

    /** One of the marks, around its place. [degrees] is the way it heads, clockwise from the top of the page, for the games that say it. */
    open fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float, degrees: Float) = symbol(sign.kind, sign.done, sign.color, x, y, radius)

    /** A mark as the game draws it: a disc for a shop, a ring for a race, a cross for one that is won. */
    fun Pen.symbol(kind: RoadMark, done: Boolean, color: Int, x: Float, y: Float, radius: Float) {
        val inner = radius * .62f
        when {
            done -> for (pass in 0..1) {
                val c = if (pass == 0) Pen.BLACK else color
                val w = if (pass == 0) radius * .85f else radius * .42f
                line(x - inner, y - inner, x + inner, y + inner, c, w)
                line(x - inner, y + inner, x + inner, y - inner, c, w)
            }
            kind == RoadMark.PursuitBreaker -> {
                path.rewind()
                path.moveTo(x - radius, y - radius * .8f)
                path.lineTo(x + radius, y - radius * .8f)
                path.lineTo(x, y + radius)
                path.close()
                for ((c, w) in listOf(Pen.BLACK to 9f, color to 4f)) {
                    stroke(c, w)
                    canvas.drawPath(path, paint)
                }
            }
            kind.event -> {
                stroke(Pen.BLACK, radius * .9f)
                canvas.drawCircle(x, y, radius * .72f, paint)
                stroke(color, radius * .5f)
                canvas.drawCircle(x, y, radius * .72f, paint)
            }
            else -> {
                disc(x, y, radius + if (kind.car) 5f else 3f, Pen.BLACK)
                if (kind == RoadMark.Helicopter) disc(x, y, radius + 3f, INK)
                disc(x, y, radius, color)
                if (kind.car) disc(x, y, radius * .35f, Pen.BLACK)
            }
        }
    }

    protected open fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) = rotated(degrees, x, y) {
        path.rewind()
        path.moveTo(x, y - 38f)
        path.lineTo(x + 26f, y + 27f)
        path.lineTo(x, y + 14f)
        path.lineTo(x - 26f, y + 27f)
        path.close()
        stroke(Pen.BLACK, 11f)
        paint.strokeJoin = Paint.Join.ROUND
        canvas.drawPath(path, paint)
        fill(color)
        canvas.drawPath(path, paint)
    }

    companion object {
        /** How high the plates are, with their distance from the edge. */
        private const val PLATE = 82f

        /** The colour of the way and of the goal. */
        const val GOAL = 0xff52b4ff.toInt()
        private const val RULE = 0xff27464f.toInt()
    }
}
