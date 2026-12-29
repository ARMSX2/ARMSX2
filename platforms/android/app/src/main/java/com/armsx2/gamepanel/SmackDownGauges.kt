// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** The six possible places on the ring display, in pairs from the top down. */
internal class SmackDownGauges : GameGauges() {
    override val bar = BarColours(BLACK, SILVER, BLUE)

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("body" in pictures) add(Item.Health)
        if ("ready" in pictures && "empty" in pictures) add(Item.Energy)
    }

    private val steel = Paint().apply {
        shader = LinearGradient(100f, 80f, 1160f, 720f, 0xff1f334d.toInt(), 0xff080b14.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(steel)
        for (x in -1000..2200 step 96) {
            line(x + 240f, -400f, x - 480f, 1200f, 0x13000000, 54f)
            line(x + 270f, -400f, x - 450f, 1200f, 0x127db8f9, 3f)
        }
    }

    private fun GamePanelFrame.value(i: Int) = values[Field.Points.ordinal + i]

    override fun Pen.draw(v: GamePanelFrame) {
        val rows = (0..2).filter { v.value(20 * it) != 0 || v.value(20 * it + 10) != 0 }
        if (rows.isEmpty()) return
        val height = 800f * tall / rows.size
        val first = at(0f)
        line(640f, first, 640f, at(800f), 0xff51647d.toInt(), 2f)
        for ((row, pair) in rows.withIndex()) {
            val y = first + row * height
            if (row != 0) line(0f, y, 1280f, y, 0xff51647d.toInt(), 2f)
            for (side in 0..1) {
                val start = 10 * (2 * pair + side)
                if (v.value(start) == 0) continue
                val middle = 320f + side * 640f
                val direction = if (side == 0) 1f else -1f
                val colours = v.value(start + 9)
                val pad = v.value(start + 6)
                val stock = v.value(start + 8)
                val charge = v.value(start + 7)
                if (rows.size == 1) {
                    plate(v.text(start, 6), middle, y + 66f * tall, 98f * tall, 64f * tall)
                    controller(pad, middle - direction * 214f, y + 181f * tall, 34f)
                    body(colours, middle, y + 358f * tall, 438f * tall)
                    icons(stock, middle, y + 652f * tall, 106f, direction)
                    meter(charge, colours, middle, y + 750f * tall, 528f, 40f * tall, direction)
                } else {
                    val x = middle + direction * 78f
                    plate(v.text(start, 6), middle, y + height * .15f, height * .23f, 42f * tall)
                    body(colours, middle - direction * 214f, y + height * .63f, height * .62f)
                    controller(pad, x, y + height * .405f, 25f * tall)
                    icons(stock, x, y + height * .64f, 72f, direction)
                    meter(charge, colours, x, y + height * .875f, 384f, 22f * tall, direction)
                }
            }
        }
    }

    private fun Pen.plate(name: String, x: Float, y: Float, height: Float, size: Float) {
        val topEdge = y - height / 2
        val base = y + height / 2
        path.rewind()
        path.moveTo(x - 286f, topEdge)
        path.lineTo(x + 308f, topEdge)
        path.lineTo(x + 286f, base)
        path.lineTo(x - 308f, base)
        path.close()
        fill(BLACK)
        canvas.drawPath(path, paint)
        line(x - 286f, topEdge, x + 308f, topEdge, 0xff617492.toInt(), 2f)
        line(x - 308f, base, x + 286f, base, BLUE, 4f)
        label(name, x, y + size * .335f, size, SILVER, Pen.CENTER, true, 556f, TYPE)
    }

    private fun Pen.controller(pad: Int, x: Float, y: Float, h: Float) {
        val left = PAD_LEFT[pad]
        val topEdge = PAD_TOP[pad]
        val width = PAD_WIDTH[pad]
        val w = width * h / 8f
        if (!pictures.part(canvas, "pads", left, topEdge, left + width, topEdge + 8, x - w / 2, y - h / 2, w, h, SILVER)) {
            val size = maxOf(32f, h * 1.18f)
            label(if (pad == 0) "COM" else "${pad}P", x, y + size * .35f, size, SILVER, Pen.CENTER, true)
        }
    }

    private fun Pen.body(colours: Int, x: Float, y: Float, h: Float) {
        if ("body" !in pictures) {
            for (i in 0..3) {
                val cy = y + (i - 1.5f) * h / 4
                val size = minOf(48f * tall, h / 6)
                label(PARTS[i], x, cy + size * .35f, size, colour(colours, i), Pen.CENTER, true)
            }
            return
        }
        val scale = h / 51f
        fun part(index: Int, l: Int, t: Int, r: Int, b: Int) {
            pictures.part(
                canvas, "body", l, t, r, b,
                x + (l - 16) * scale, y + (t - 31.5f) * scale, (r - l) * scale, (b - t) * scale, colour(colours, index),
            )
        }
        part(0, 12, 6, 20, 14)
        part(1, 9, 14, 23, 34)
        part(2, 3, 15, 9, 37)
        part(2, 23, 15, 29, 37)
        part(3, 9, 34, 23, 57)
    }

    private fun Pen.icons(stock: Int, x: Float, y: Float, size: Float, direction: Float) {
        val count = stock ushr 4
        for (i in 0 until count) {
            val cx = x + direction * (i - (count - 1) * .5f) * size
            val ready = i < (stock and 15)
            if (!picture(if (ready) "ready" else "empty", cx - size / 2, y - size / 2, size, size)) {
                label("S", cx, y + size * .27f, size * .78f, if (ready) GOLD else DIM, Pen.CENTER, true)
            }
        }
    }

    private fun Pen.meter(charge: Int, colours: Int, x: Float, y: Float, width: Float, height: Float, direction: Float) {
        val start = x - width / 2
        val edge = y - height / 2
        box(start - 5, edge - 5, width + 10, height + 10, BLACK, 0f)
        box(start, edge, width, height, 0xff293347.toInt(), 0f)
        // The game's moving texture has 68 pixels of fill beyond its transparent end.
        val fill = (charge * 68 / 100) * width / 68
        val from = if (direction > 0) start else start + width - fill
        box(from, edge, fill, height, colour(colours, 4), 0f)
        box(from, edge, fill, height * .28f, 0x50ffffff, 0f)
        box(from, y + height * .18f, fill, height * .32f, 0x50000000, 0f)
    }

    private companion object {
        val BLACK = 0xff03050b.toInt()
        val SILVER = 0xffe7ecf4.toInt()
        val BLUE = 0xff0096ff.toInt()
        val GOLD = 0xfff0d223.toInt()
        val DIM = 0xff8690a3.toInt()
        val TYPE = GameFont("type", GameFont.Table("type letters"), capital = 9f, base = 14f, space = 7, narrowest = .5f)
        val PARTS = listOf("HEAD", "BODY", "ARMS", "LEGS")
        val COLOURS = intArrayOf(BLUE, 0xff49fc33.toInt(), 0xfffff00a.toInt(), 0xfffc7233.toInt(), 0xffff1414.toInt())
        val PAD_LEFT = intArrayOf(87, 64, 82, 105, 64, 87, 64)
        val PAD_TOP = intArrayOf(78, 58, 58, 58, 68, 68, 78)
        val PAD_WIDTH = intArrayOf(30, 16, 21, 22, 21, 22, 21)

        fun colour(colours: Int, index: Int) = COLOURS[(colours ushr (index * 4)) and 15]
    }
}
