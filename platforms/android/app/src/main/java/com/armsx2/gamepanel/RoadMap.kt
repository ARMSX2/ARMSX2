// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.INK
import kotlin.math.abs
import kotlin.math.min

/** The map of a Need for Speed game, with the player, the way to his goal and what the game marks on its own. */
internal open class RoadMap(private val accent: Int) {
    /** Whether a mark beyond the map waits at its edge, in its direction. */
    protected open fun waits(sign: RoadSign): Boolean = true

    /**
     * Draws the part of it around the player that fits into a box, but nothing beyond the map's own edges. [size] is that of the
     * whole map, and [larger] how much larger than usual the marks are.
     */
    fun Pen.map(v: GamePanelFrame, signs: List<RoadSign>, left: Float, top: Float, w: Float, h: Float, size: Float, larger: Float, arrow: Float = larger) {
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
        val roomX = ((size - w) / 2 / k).coerceAtLeast(0f)
        val roomY = ((size - h) / 2 / k).coerceAtLeast(0f)
        val east = v[Field.East].toFloat().coerceIn(-roomX, roomX)
        val north = v[Field.North].toFloat().coerceIn(-roomY, roomY)
        val x = middleX - east * k
        val y = middleY + north * k
        if (!picture("city", x - size / 2, y - size / 2, size, size)) {
            for (i in -8..8) {
                line(x + i * size / 16, y - size / 2, x + i * size / 16, y + size / 2, RULE)
                line(x - size / 2, y + i * size / 16, x + size / 2, y + i * size / 16, RULE)
            }
        }
        under(x, y, k, larger)
        val route = v[Field.Route]
        if (route > 1) {
            path.rewind()
            for (i in 0 until route) {
                val px = x + v.pointX(RoadSign.ROUTE_AT + i) * k
                val py = y - v.pointY(RoadSign.ROUTE_AT + i) * k
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            for ((color, width) in listOf(Pen.BLACK to 15f, GOAL to 9f)) {
                stroke(color, width)
                paint.strokeJoin = Paint.Join.ROUND
                canvas.drawPath(path, paint)
            }
        }
        val playerX = x + v[Field.East] * k
        val playerY = y - v[Field.North] * k
        // The first ones go on top, and the other cars over the player's own, whose arrow is larger than they are.
        for (sign in signs.asReversed().filter { !it.kind.car } + null + signs.filter { it.kind.car }) {
            if (sign == null) {
                enlarged(arrow, playerX, playerY) { arrow(playerX, playerY, v[Field.Facing].toFloat(), accent) }
                continue
            }
            val dx = x + sign.east * k - middleX
            val dy = y - sign.north * k - middleY
            val room = min((w / 2 - 26f) / abs(dx).coerceAtLeast(1f), (h / 2 - 26f) / abs(dy).coerceAtLeast(1f))
            val reach = if (waits(sign)) min(1f, room) else 1f
            enlarged(larger, middleX + dx * reach, middleY + dy * reach) {
                mark(sign, middleX + dx * reach, middleY + dy * reach, if (sign.goal) 16f else if (sign.kind.car) 10f else 13f)
                if (sign.goal) {
                    stroke(GOAL, 5f)
                    canvas.drawCircle(middleX + dx * reach, middleY + dy * reach, 26f, paint)
                }
            }
        }
        canvas.restore()
    }

    /** What stays in its place on the map, below everything else. The map's middle is at [x], [y], and [k] is the size of one of its parts. */
    protected open fun Pen.under(x: Float, y: Float, k: Float, larger: Float) {}

    /** One of the marks, around its place. */
    open fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float) = symbol(sign.kind, sign.done, sign.color, x, y, radius)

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

    protected open fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) {
        canvas.save()
        canvas.rotate(degrees, x, y)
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
        canvas.restore()
    }

    companion object {
        /** The colour of the way and of the goal. */
        const val GOAL = 0xff52b4ff.toInt()
        private const val RULE = 0xff27464f.toInt()
    }
}
