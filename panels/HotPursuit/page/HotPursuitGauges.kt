// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Typeface
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.cos
import kotlin.math.sin

internal class HotPursuitGauges : GameGauges() {
    override val bar = BarColours(ASPHALT, WHITE, AMBER)
    override fun draws(pictures: Pictures) = buildSet {
        add(Item.Rank)
        add(Item.Lap)
        add(Item.Times)
        if ("dial" in pictures && "needle" in pictures) add(Item.Speed)
    }

    private val italic = Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC)
    private val large = LargerLetters(PLACE, CLOCK, SPEED)

    // The original letters have black edges. Keep the light interiors to tint over the dark strips.
    override fun recolour(name: String, pixels: IntArray) {
        if (name == "needle" || name == "dial") return
        for (i in pixels.indices) {
            val white = (pixels[i] and 255) * (pixels[i] ushr 24) / 220
            pixels[i] = (white.coerceAtMost(255) shl 24) or 0xffffff
        }
    }

    override fun pictures(textures: Map<String, Bitmap>) = large.of(textures)

    override fun Pen.ground() {
        canvas.drawColor(ASPHALT)
        for (i in -32..80) {
            val x = i * 20f
            line(x - top * .4f, top, x - bottom * .4f, bottom, WEAVE, 6f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = HotPursuitFrame(v)
        val rank = panel.rank
        val ending = when (rank) {
            1 -> "st"
            2 -> "nd"
            3 -> "rd"
            else -> "th"
        }
        label(rank.toString(), 329f, at(283f), 338f * tall, AMBER, RIGHT, width = 286f, font = PLACE, face = italic)
        label(ending, 339f, at(137f), 136f * tall, AMBER, width = 192f, font = SPEED, face = italic)
        label("/" + panel.cars, 339f, at(285f), 151f * tall, WHITE, width = 211f, font = SPEED, face = italic)
        val lap = "${panel.lap}/${panel.laps}"
        if (panel.dialEnd > 0 && "dial" in pictures && "needle" in pictures) {
            strip("Lap", lap, 28f, 343f, 124f, true)
            strip("Record", time(panel.bestLap), 28f, 487f, 124f, true)
            strip("Current", time(panel.lapTime), 28f, 631f, 124f, true)
            dial(v)
        } else {
            strip("Lap", lap, 577f, 70f, 201f)
            strip("Record", time(panel.bestLap), 36f, 336f, 200f)
            strip("Current", time(panel.lapTime), 36f, 558f, 204f)
        }
    }

    private fun Pen.strip(title: String, reading: String, x: Float, y: Float, h: Float, compact: Boolean = false) {
        val split = if (compact) 232f else if (title == "Lap") 806f else 436f
        val edge = if (compact) 634f else 1244f
        val caption = if (compact) 54f else 91f
        val size = if (compact) 78f else if (title == "Lap") 126f else 147f
        box(x, at(y), edge - x, h * tall, if (title == "Record") SMOKE else GLASS, 0f)
        label(title, split, at(y + h / 2 + .35f * caption), caption * tall, AMBER, RIGHT, true, split - x - 20f, CLOCK)
        label(reading, edge - 20f, at(y + h / 2 + .35f * size), size * tall,
            if (reading.startsWith('-')) SILVER else WHITE, RIGHT, true, edge - split - 42f, CLOCK)
    }

    private fun Pen.dial(v: GamePanelFrame) {
        val panel = HotPursuitFrame(v)
        val k = grow(4.35f, 4.62f)
        val x = 1258f - 128f * k
        val y = at(313f) - 64f * k
        val cx = x + 77f * k
        val cy = y + 72f * k
        val end = panel.dialEnd.toFloat()
        picture("dial", x, y, 128f * k, 128f * k)

        // The red sector begins at the previous half-thousand, on a sweep of 170 degrees.
        val start = 135f + 170f * (panel.redLine / 500 * 500) / end
        path.rewind()
        for (i in 0..32) {
            val a = Math.toRadians((start + (338f - start) * i / 32f).toDouble())
            val px = x + (74f + 52f * cos(a).toFloat()) * k
            val py = y + (71f + 52f * sin(a).toFloat()) * k
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(RED, 5f * k)
        canvas.drawPath(path, paint)
        val needle = 45f + 170f * (panel.revs / end).coerceIn(0f, 1f)
        rotated(needle, cx, cy) { picture("needle", cx - 12f * k, cy - 56f * k, 24f * k, 112f * k) }
        disc(cx, cy, 12f * k, GLASS)
        val shift = panel.gear
        val gear = if (shift < 0) "N" else if (shift == 0) "R" else shift.toString()
        label(gear, cx, cy + 5f * k, 19f * k, WHITE, Pen.CENTER, width = 16f * k, font = SPEED, face = italic)
        label("${panel.revs} RPM", x + 90f * k, y + 119f * k, 13f * k, WHITE, Pen.CENTER, true, 66f * k)
        box(681f, at(594f), 576f, 161f * tall, GLASS, 0f)
        label(panel.speed.toString(), 1065f, at(731f), 162f * tall, AMBER, RIGHT, width = 353f, font = SPEED, face = italic)
        label(if (panel.miles == 1) "MPH" else "KM/H", 1239f, at(716f), 50f * tall, WHITE, RIGHT, true, 148f)
    }

    private fun time(ms: Int) = when {
        ms < 0 -> "--:--:--"
        ms < 60000 -> "%d.%02d".format(Locale.ROOT, ms / 1000, ms / 10 % 100)
        else -> "%d:%02d.%02d".format(Locale.ROOT, ms / 60000, ms / 1000 % 60, ms / 10 % 100)
    }

    private companion object {
        const val ASPHALT = 0xff202832.toInt()
        const val WEAVE = 0xff252e39.toInt()
        const val GLASS = 0xe40b0e12.toInt()
        const val SMOKE = 0xdd333a41.toInt()
        const val AMBER = 0xffeda84d.toInt()
        const val WHITE = 0xfff8f7ef.toInt()
        const val SILVER = 0xffbcc2cb.toInt()
        const val RED = 0xffcc3729.toInt()
        val SPEED = GameFont(
            "speed", GameFont.Rows(
                28, GameFont.Row(7, "d51", 66, 94, 197, 221, 266, 283),
                GameFont.Row(50, "0s8r", 119, 144, 145, 169, 195, 220, 220, 244),
                GameFont.Row(93, "ht", 143, 170, 244, 264), GameFont.Row(136, "n", 169, 193),
                GameFont.Row(180, "2", 194, 218), GameFont.Row(223, "3", 194, 218), GameFont.Row(266, "4", 194, 219),
                GameFont.Row(351, "/97", 31, 58, 218, 242, 242, 265), GameFont.Row(395, "6", 217, 241),
            ), capital = 23f, base = 26f, steady = true, scale = 2,
        )
        val PLACE = GameFont(
            "place", GameFont.Rows(66, *"248563971".mapIndexed { i, ch ->
                GameFont.Row(22 + i * 106, ch.toString(), 0, 62)
            }.toTypedArray()), capital = 62f, base = 64f, scale = 2,
        )
        val CLOCK = GameFont(
            "clock", GameFont.Rows(
                19,
                GameFont.Row(0, "5.", 40, 49, 104, 108),
                GameFont.Row(20, "u", 60, 69),
                GameFont.Row(40, "t1:", 90, 96, 97, 103, 104, 108),
                GameFont.Row(60, "46eL", 39, 49, 49, 58, 59, 68, 69, 78),
                GameFont.Row(80, "7a", 49, 58, 69, 78),
                GameFont.Row(100, "C8", 26, 38, 49, 58),
                GameFont.Row(120, "9", 49, 58),
                GameFont.Row(140, "0-", 69, 78, 97, 103),
                GameFont.Row(160, "c2/", 49, 59, 69, 79, 97, 103),
                GameFont.Row(180, "Rdn3", 26, 38, 49, 58, 59, 68, 69, 78),
                GameFont.Row(200, "or", 59, 69, 89, 97),
                GameFont.Row(220, "p", 59, 68),
            ), capital = 11f, base = 15f, gap = 1, steady = true, scale = 5, blur = .57f,
        )
    }
}
