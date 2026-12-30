// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Rect
import android.graphics.Typeface
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale

/** The timed run in Burnout Revenge. */
internal class BurnoutRevengeGauges : GameGauges() {
    private val italic = Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC)
    private val large = LargerLetters(CLOCK, TYPE)

    override val bar = BarColours(DARK, CREAM, AMBER)

    override fun draws(pictures: Pictures) = setOf(Item.Speed, Item.Times, Item.Goal, Item.Energy)

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val made = HashMap(textures)
        val top = textures["clock top"]
        val bottom = textures["clock bottom"]
        if (top != null && bottom != null) {
            // The two punctuation marks share a column. Give each its own place beside the nine.
            val clock = Bitmap.createBitmap(64, 128, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(clock)
            canvas.drawBitmap(top, 0f, 0f, null)
            canvas.drawBitmap(bottom, 0f, 64f, null)
            canvas.drawBitmap(top, Rect(53, 0, 60, 13), Rect(24, 101, 31, 114), null)
            canvas.drawBitmap(top, Rect(53, 23, 59, 27), Rect(33, 119, 39, 123), null)
            made["clock"] = clock
        }
        textures["plate"]?.let { tile ->
            val plate = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(plate)
            for (y in 0..15) for (x in 0..15) canvas.drawBitmap(tile, x * 8f, y * 8f, null)
            made["plate"] = plate
        }
        return large.of(made)
    }

    override fun Pen.ground() {
        canvas.drawColor(DARK)
        if ("plate" in pictures) {
            for (y in -1..3) for (x in -1..4) picture("plate", x * 320f, y * 320f, 320f, 320f)
        } else {
            for (y in -15..55) line(left, y * 20f, right, y * 20f, GRID)
            for (x in -10..74) line(x * 20f, top, x * 20f, bottom, GRID)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = BurnoutRevengeFrame(v)
        val medal = panel.medal.coerceIn(0, 2)
        val tint = MEDAL_COLOURS[medal]
        val side = grow(160f, 186f)
        val cy = at(94f)
        if (!picture(MEDALS[medal], 36f, cy - side / 2, side, side)) {
            disc(36f + side / 2, cy, side * .4f, tint)
            disc(36f + side / 2, cy, side * .34f, DARK)
            disc(36f + side / 2, cy, side * .30f, tint)
        }
        label(MEDALS[medal].uppercase(Locale.ROOT), 42f + side, at(116f), 64f * tall, tint, width = 232f, font = TYPE, face = italic)
        clock(panel.aimCount, 145f, 144f, 725f)
        line(40f, at(189f), 1240f, at(189f), tint, 3f)
        label("TIME", 64f, at(326f), 92f * tall, AMBER, width = 260f, font = TYPE, face = italic)
        clock(panel.lapTime, 357f, 182f, 856f)

        box(0f, at(405f), 1280f, 236f * tall, 0x89000000.toInt(), 0f)
        line(0f, at(405f), 1280f, at(405f), AMBER, 4f)
        line(0f, at(641f), 1280f, at(641f), AMBER, 4f)
        label("SPEED", 64f, at(552f), 82f * tall, AMBER, width = 264f, font = TYPE, face = italic)
        val speed = panel.speed.toString()
        val size = 253f * tall
        label(speed, 944f, at(613f), size, CREAM, RIGHT, width = 580f, font = TYPE, face = italic)
        canvas.save()
        canvas.clipRect(340f, at(550f), 960f, at(636f))
        label(speed, 944f, at(613f), size, AMBER, RIGHT, width = 580f, font = TYPE, face = italic)
        canvas.restore()
        label(if (panel.miles == 1) "MPH" else "KM/H", 1216f, at(610f), 86f * tall, AMBER, RIGHT, width = 240f, font = TYPE, face = italic)

        val length = 1024f * panel.factor / 4f
        val fill = 1024f * panel.boost / 1000f
        tread(length, RUBBER, STEEL)
        if (fill > 0f) tread(fill, EMBER, FLAME)
        if (panel.factor > 1) {
            label("X" + panel.factor, 1216f, at(754f), 93f * tall, CREAM, RIGHT, width = 118f, font = TYPE, face = italic)
        }
    }

    private fun Pen.clock(ms: Int, y: Float, size: Float, width: Float) {
        val time = "%d:%02d.%02d".format(Locale.ROOT, ms / 60000, ms / 1000 % 60, ms / 10 % 100)
        label(time, 1216f, at(y), size * tall, CREAM, RIGHT, width = width, font = CLOCK, face = italic)
    }

    private fun Pen.tread(length: Float, background: Int, colour: Int) {
        val y = at(679f)
        val h = 88f * tall
        box(52f, y, length, h, background, 0f)
        canvas.save()
        canvas.clipRect(52f, y, 52f + length, y + h)
        for (i in 0..15) {
            val x = 52f + 64f * i
            if (!picture("tread", x, y, 64f, h, colour)) {
                line(x + 12, y + h * .4f, x + 36, y + h * .1f, colour, 12f)
                line(x + 12, y + h * .6f, x + 36, y + h * .9f, colour, 12f)
            }
        }
        canvas.restore()
    }

    private companion object {
        const val DARK = 0xff0c0c0e.toInt()
        const val GRID = 0xff212124.toInt()
        const val AMBER = 0xffefb933.toInt()
        const val CREAM = 0xfffaeac1.toInt()
        const val RUBBER = 0xff080808.toInt()
        const val STEEL = 0xff696769.toInt()
        const val EMBER = 0xffd64008.toInt()
        const val FLAME = 0xffffd964.toInt()
        val MEDALS = listOf("bronze", "silver", "gold")
        val MEDAL_COLOURS = intArrayOf(0xffe39264.toInt(), 0xffd7d7e9.toInt(), AMBER)

        val CLOCK = GameFont(
            "clock",
            GameFont.Rows(
                30, GameFont.Row(0, "013", 0, 21, 22, 31, 32, 52), GameFont.Row(31, "245", 0, 23, 24, 43, 44, 63),
                GameFont.Row(62, "678", 0, 20, 21, 38, 39, 61), GameFont.Row(93, "9:.", 0, 21, 24, 31, 33, 39),
            ),
            capital = 30f, base = 30f, gap = 3, steady = true, scale = 4,
        )
        val TYPE = GameFont(
            "type",
            GameFont.Rows(
                29, GameFont.Row(261, "02", 72, 89, 90, 108), GameFont.Row(307, "X1", 148, 171, 172, 184),
                GameFont.Row(297, "36", 48, 65, 66, 83), GameFont.Row(417, "4", 58, 76), GameFont.Row(350, "5", 18, 35),
                GameFont.Row(277, "7", 190, 206), GameFont.Row(260, "8", 109, 126), GameFont.Row(358, "9", 0, 17),
                GameFont.Row(237, "G", 0, 20), GameFont.Row(38, "O", 215, 236), GameFont.Row(230, "L", 108, 124),
                GameFont.Row(418, "D", 17, 38), GameFont.Row(151, "S", 125, 145), GameFont.Row(160, "I", 240, 247),
                GameFont.Row(387, "V", 64, 87), GameFont.Row(321, "E", 109, 126), GameFont.Row(267, "RM", 22, 41, 42, 71),
                GameFont.Row(448, "B", 0, 21), GameFont.Row(304, "Z", 127, 147), GameFont.Row(388, "N", 0, 23),
                GameFont.Row(233, "T", 51, 71), GameFont.Row(380, "H", 24, 44), GameFont.Row(231, "P", 87, 107),
                GameFont.Row(274, "K", 127, 147), GameFont.Row(39, "/", 127, 142),
            ),
            capital = 29f, base = 29f, gap = 2, steady = true, scale = 2,
        )
    }
}
