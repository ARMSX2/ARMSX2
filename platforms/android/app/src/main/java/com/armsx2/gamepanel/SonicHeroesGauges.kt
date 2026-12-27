// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import java.util.Locale
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.sin

/** Sonic Heroes: score, time and rings in the game's digits, and the team's emblems below the gauge of the Team Blast. */
internal class SonicHeroesGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) DRAWN else emptySet()

    override val bar = BarColours(0xff0020c8.toInt(), YELLOW, YELLOW)

    private val edge = Path()

    /** The three colours with their jagged edges, as on the card before a stage. */
    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        jagged(0f, SPLIT, RED)
        jagged(1280f, 1250f, YELLOW)
    }

    private fun Pen.jagged(from: Float, to: Float, color: Int) {
        val out = if (to > from) TOOTH else -TOOTH
        val corners = teeth(top, bottom)
        edge.rewind()
        edge.moveTo(from, corners.first().first)
        for ((y, tip) in corners) edge.lineTo(if (tip) to + out else to, y)
        edge.lineTo(from, corners.last().first)
        edge.close()
        fill(color)
        canvas.drawPath(edge, paint)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        numbers(v)
        blast(v, top + 28)
        val y = top + 28 + 34 * K
        team(v, y + (bottom - y - 114 * K) / 2 + 72 * K)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    // ---- Score, time and rings ----

    private fun Pen.numbers(v: GamePanelFrame) {
        val row = (bottom - top - 2 * MARGIN) * 0.36f
        val y = top + MARGIN
        val score = "%08d".format(Locale.ROOT, v.value(SCORE))
        caption("SCORE", y)
        val under = y + 58
        plate(under - 8, 94f)
        digits(score, MARGIN, under, 58f)
        // The zeros in front are pale.
        val pale = score.length - v.value(SCORE).toString().length
        if (pale > 0) box(MARGIN, under, pale * 58f, 80f, PLATE and 0xffffff or (0xa0 shl 24), 0f)
        caption("TIME", y + row)
        plate(y + row + 50, 94f)
        digits(timeOf(v.value(TIME)), MARGIN, y + row + 58, 58f)
        val low = bottom - MARGIN - 124
        caption("RINGS", low - 60)
        plate(low - 6, 136f)
        picture("ring_001", MARGIN - 6, low, 124f, 124f)
        digits("%03d".format(Locale.ROOT, v.value(RINGS)), MARGIN + 134, low + 2, 100f)
    }

    private fun Pen.plate(y: Float, high: Float) = box(MARGIN - 12, y, 484f, high, PLATE, 12f)

    private fun Pen.caption(text: String, y: Float) = label(text, MARGIN + 4, y + 34, 38f, YELLOW, bold = true)

    /** The game's digits, each [wide] units after the one before. */
    private fun Pen.digits(text: String, x: Float, y: Float, wide: Float) {
        val k = wide / PITCH
        for ((i, ch) in text.withIndex()) {
            val at = "0123456789:".indexOf(ch)
            val left = x + i * wide
            canvas.save()
            canvas.clipRect(left, y, left + wide, y + CELL_HEIGHT * k)
            pictures.draw(canvas, "a", left - (at % 6 * CELL_WIDTH + 1.4f) * k, y - (at / 6 * CELL_HEIGHT + 0.5f) * k, 128 * k, 128 * k)
            canvas.restore()
        }
    }

    // ---- The gauge ----

    private val flames = Paint()

    private fun Pen.blast(v: GamePanelFrame, y: Float) {
        val left = X - 64 * K
        val share = v.value(CHARGE) / 1000f
        picture("sfa_001", left, y, 128 * K, 16 * K)
        when (v.value(BLAST)) {
            READY -> {
                picture("sfa_011", X - 16 * K, y + 15 * K, 32 * K, 16 * K)
                pictures.draw(canvas, "sfa_015", X - 28 * K, y + 15 * K, 16 * K, 16 * K)
                canvas.save()
                canvas.rotate(180f, X, y + 23 * K)
                pictures.draw(canvas, "sfa_015", X - 28 * K, y + 15 * K, 16 * K, 16 * K)
                canvas.restore()
            }
            BURNING -> {
                flames.shader = LinearGradient(0f, y, 0f, y + 14 * K, 0xb0ff9a00.toInt(), 0xb0ff1400.toInt(), Shader.TileMode.CLAMP)
                canvas.save()
                canvas.clipRect(left, y, left + 128 * K * share, y + 16 * K)
                canvas.drawRoundRect(left, y + K, left + 128 * K, y + 14 * K, 6 * K, 6 * K, flames)
                canvas.restore()
            }
            else -> {
                pictures.draw(canvas, "sfa_003", left, y, 128 * K, 16 * K)
                if (share <= 0) return
                val wide = 102 * share
                pictures.draw(canvas, "sfa_005", left + 9 * K, y + 4 * K, 8 * K, 8 * K)
                pictures.draw(canvas, "sfa_005", left + (9 + wide) * K, y + 4 * K, 8 * K, 8 * K)
                pictures.draw(canvas, "sfa_007", left + 13 * K, y + 4 * K, wide * K, 8 * K)
            }
        }
    }

    // ---- The team, in the game's own places around the middle of the leader's emblem ----

    private fun Pen.team(v: GamePanelFrame, y: Float) {
        val leader = v.value(LEADER).coerceIn(0, 2)
        flight(v.value(FLIGHT), y)
        path.rewind()
        path.moveTo(X - 24 * K, y - 45 * K)
        path.lineTo(X + 21 * K, y - 45 * K)
        path.lineTo(X, y)
        path.close()
        fill(NIGHT)
        canvas.drawPath(path, paint)
        emblem(v, nextOf(leader), X - 24 * K, y - 45 * K, SMALL * K, 120f)
        emblem(v, previousOf(leader), X + 21 * K, y - 45 * K, SMALL * K, 200f)
        picture("fchg_001", X - 73 * K, y - 54 * K, 20 * K, 20 * K)
        picture("fchg_003", X + 50 * K, y - 54 * K, 20 * K, 20 * K)
        emblem(v, leader, X, y, K, 0f)
    }

    private fun Pen.emblem(v: GamePanelFrame, hero: Int, x: Float, y: Float, k: Float, turned: Float) {
        val left = x - 31 * k
        val above = y - 28 * k
        canvas.save()
        canvas.rotate(turned, x, y)
        pictures.draw(canvas, PLATES[hero], left, above, 64 * k, 64 * k)
        for (i in 0 until v.value(LEVEL + hero).coerceIn(0, 3)) {
            val (u, down) = DOTS[i]
            fill(0xff8fd0d8.toInt())
            canvas.drawCircle(left + u * k, above + down * k, 3.4f * k, paint)
            fill(0xffeefcfc.toInt())
            canvas.drawCircle(left + u * k, above + down * k, 2.4f * k, paint)
        }
        canvas.restore()
        pictures.draw(canvas, HEADS[hero], left - k, above - k, 64 * k, 64 * k)
        if (v.value(BLOCKED) shr hero and 1 != 0) pictures.draw(canvas, "nofchg_001", left, above - 3 * k, 64 * k, 64 * k, 0xb4eeeef2.toInt())
    }

    /** The ring with the wing. What is left of the flight shows green through its slot. */
    private fun Pen.flight(left: Int, y: Float) {
        if (left < 0) return
        disc(X, y, 40 * K, 0xff4b3a78.toInt())
        val end = endOf(left)
        if (left > 0) {
            path.rewind()
            var angle = START
            while (angle <= end) {
                val turn = Math.toRadians(angle.toDouble())
                val x = X + 36.5f * K * cos(turn).toFloat()
                val down = y + 36.5f * K * sin(turn).toFloat()
                if (angle == START) path.moveTo(x, down) else path.lineTo(x, down)
                angle += 1f
            }
            stroke(0xff5ae800.toInt(), 7 * K)
            paint.strokeCap = Paint.Cap.BUTT
            canvas.drawPath(path, paint)
        }
        pictures.draw(canvas, "flymeter_005", X - 64 * K, y - 64 * K, 128 * K, 128 * K)
    }

    internal companion object {
        const val SCORE = 0
        const val TIME = 1
        const val RINGS = 2
        const val BLAST = 3
        const val CHARGE = 4
        const val LEADER = 5
        const val LEVEL = 6
        const val BLOCKED = 9
        const val FLIGHT = 10

        const val CHARGING = 0
        const val READY = 1
        const val BURNING = 2

        /** Of hundredths of a second. */
        fun timeOf(time: Int) = "%02d:%02d:%02d".format(Locale.ROOT, time / 6000, time / 100 % 60, time % 100)

        /**
         * The corners of a jagged edge that covers all from [top] to [bottom]: how far down each is, and whether it is the tip of a tooth.
         * They are in fixed places, so that the edge goes on from the panel's bar to the page.
         */
        fun teeth(top: Float, bottom: Float): List<Pair<Float, Boolean>> =
            (floor(top / HALF_TOOTH).toInt()..ceil(bottom / HALF_TOOTH).toInt()).map { it * HALF_TOOTH to (it % 2 != 0) }

        /** Who takes the lead with triangle, and with circle. */
        fun nextOf(leader: Int) = (leader + 2) % 3
        fun previousOf(leader: Int) = (leader + 1) % 3

        /** Where the green ends, clockwise from the right, for what is left in thousandths: as in the game, for each tenth. */
        fun endOf(left: Int): Float {
            val tenths = left.coerceIn(0, 1000) / 100
            val more = left.coerceIn(0, 1000) % 100 / 100f
            return ENDS[tenths] + (ENDS[minOf(tenths + 1, 10)] - ENDS[tenths]) * more
        }

        private const val START = -15f
        private val ENDS = floatArrayOf(START, -5f, 9f, 21f, 34f, 47f, 70f, 88f, 118f, 141f, 155f)

        /** Of speed, power and flight. */
        private val PLATES = listOf("fchg_011", "fchg_007", "fchg_009")
        private val HEADS = listOf("fchg_017", "fchg_013", "fchg_015")

        /** The lamps of the levels on a plate, in its pixels. */
        private val DOTS = listOf(20f to 48f, 31f to 51f, 42f to 47.7f)

        val NEEDED = PLATES + HEADS + listOf("fchg_001", "fchg_003", "flymeter_005", "nofchg_001", "ring_001") +
            listOf("sfa_001", "sfa_003", "sfa_005", "sfa_007", "sfa_011", "sfa_015", "a")
        private val DRAWN = setOf(Item.Score, Item.Clock, Item.Money, Item.Energy, Item.Party)

        /** The digits are in six columns and six rows of a sheet of 128 pixels, which are no whole pixels wide and high. */
        private const val CELL_WIDTH = 128 / 7f
        private const val CELL_HEIGHT = 128 / 6f

        /** From one digit to the next on the game's screen. */
        private const val PITCH = 15.4f

        private const val NIGHT = 0xff060508.toInt()
        private const val K = 4.8f
        private const val SMALL = 0.82f
        private const val X = 893f
        private const val MARGIN = 28f
        private const val SPLIT = 500f
        private const val TOOTH = 26f
        private const val HALF_TOOTH = 64f
        private const val RED = 0xffc00000.toInt()
        private const val PLATE = 0xff8a0000.toInt()
        private const val YELLOW = 0xfff9b800.toInt()
    }
}
