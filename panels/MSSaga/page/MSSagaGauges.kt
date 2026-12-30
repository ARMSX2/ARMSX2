// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** Switch order. Blue rows fight, green ones are the replacements. */
internal class MSSagaGauges : GameGauges() {
    override val bar = BarColours(DARK, WHITE, GOLD)
    override val gameFont = GameFont(
        "pilot", GameFont.Grid(ASCII, 28, 9, 22), capital = 16f, base = 19f, gap = 1, space = 6,
        stretch = 1.19f, under = GameFont.Under("pilot", BLACK, 1f, 1.3f),
    )

    // The first six textures belong to the lineup. The menu sheets are common to all parties.
    override val ofScene = ((1 shl MSSagaFrame.PARTY) - 1) shl 1
    override fun stays(name: String) = !name.startsWith("face")

    override fun recolour(name: String, pixels: IntArray) {
        if (name != "digits") return
        // Tint the light ink of the HP and TP captions, keeping their dark outlines.
        for (y in 34..50) for (x in 0..34) {
            val i = y * 64 + x
            val pixel = pixels[i]
            val ink = (pixel and 255) - 34
            if (ink <= 0) continue
            val tint = if (x < 18) GREEN else BLUE
            fun channel(shift: Int) = (34 + ink * (tint shr shift and 255) / 255) shl shift
            pixels[i] = (pixel and 0xff000000.toInt()) or channel(16) or channel(8) or channel(0)
        }
    }

    override fun Pen.ground() {
        canvas.drawColor(DARK)
        picture("wall", left, top, right - left, bottom - top)
        box(left, top, right - left, bottom - top, 0x72000000, 0f)
    }

    private fun Pen.stat(hp: Boolean, value: Int, maximum: Int, base: Float, size: Float) {
        val x = if (hp) 0 else 18
        if (!pictures.part(canvas, "digits", x, 34, x + 18, 51, 704f, base - .83f * size, size, .94f * size)) {
            label(if (hp) "HP" else "TP", 704f, base, size, if (hp) GREEN else BLUE, width = 67f)
        }
        label("$value", 909f, base, size, WHITE, RIGHT, true, 133f, DIGITS)
        label("/$maximum", 913f, base, size, WHITE, width = 164f, font = DIGITS)
    }

    private fun Pen.energy(value: Int, base: Float, size: Float) {
        if (!pictures.part(canvas, "digits", 1, 52, 29, 64, 1101f, base - size * .7f, 63f, size * .73f)) {
            label("EN", 1101f, base, size, WHITE, width = 63f)
        }
        label("$value", 1236f, base, size, WHITE, RIGHT, true, 67f, DIGITS)
    }

    private fun Pen.level(value: Int, x: Float, base: Float, size: Float) {
        if (!pictures.part(canvas, "level", 0, 0, 20, 17, x, base - size * .84f, size * 1.14f, size * .96f)) {
            label("Lv", x, base, size, PALE, width = size * 1.14f)
        }
        label("$value", x + size * 1.24f, base, size, WHITE, width = size * 1.35f, font = DIGITS)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = MSSagaFrame(v)
        val seats = data.members.coerceIn(1, MSSagaFrame.PARTY)
        val front = minOf(seats, MSSagaFrame.FRONT)
        val unit = (708f - seats * 8f) / (seats + front * .18f)
        box(left, at(14f), right - left, 54f * tall, 0xce080d10.toInt(), 0f)
        line(left, at(14f), right, at(14f), RULE)
        line(left, at(68f), right, at(68f), RULE)
        label("Formation", 40f, at(55f), grow(44f, 52f), WHITE)
        label("CREDIT", 923f, at(54f), grow(38f, 45f), GOLD, RIGHT)
        label("${data.credit}", 1240f, at(55f), grow(43f, 51f), WHITE, RIGHT, true, 292f, DIGITS)
        var row = 87f
        for (i in 0 until seats) {
            val active = i < front
            val y = at(row)
            val height = if (active) unit * 1.18f else unit
            row += height + 8f
            val h = height * tall
            val edge = if (active) NAVY else PINE
            val band = if (active) INDIGO else TEAL
            val strip = h * .4f
            val face = "face${data.portrait(i)}"
            box(21f, y, 54f, minOf(strip + 5f, 77f), edge, 0f)
            box(66f, y, 1193f, h, edge, 0f)
            val size = minOf(57f, strip * .97f)
            label("${i + 1}", 44f, y + size * .87f, size, WHITE, CENTER, true, 39f, DIGITS)
            pictures.part(canvas, "plate", 0, 0, 256, 42, 70f, y + 4f, 1185f, h - 8f)
            box(70f, y + 4f, 1185f, h - 8f, if (active) STEEL else SAGE, 0f)
            box(70f, y + 4f, 1185f, strip - 4f, band, 0f)
            if (seats <= 2) {
                val w = minOf(422f, h * 1.1f)
                val x = if (picture(face, 73f, y + h - w * .89f - 4f, w, w * .89f)) 96f + w else 104f
                label(data.suit(i), x, y + h * .17f, grow(52f, 62f), PALE, width = 1220f - x, font = SUIT)
                label(data.pilot(i), x, y + h * .35f, grow(67f, 84f), WHITE, width = 930f - x)
                level(data.level(i), 1060f, y + h * .35f, 55f)
                enlarged(1.48f, 704f, 0f, x, y + h * .63f) {
                    stat(true, data.health(i), data.healthMax(i), 0f, 54f)
                    stat(false, data.technique(i), data.techniqueMax(i), h * .15f, 54f)
                }
                energy(data.energy(i), y + h * .75f, 52f)
                continue
            }
            val width = minOf(h * 1.35f, 188f)
            val portraitHeight = minOf(h - 8f, width)
            val x = if (picture(face, 71f, y + h - portraitHeight - 4f, width, portraitHeight)) 85f + width else 95f
            val base = y + h * .81f
            label(data.suit(i), x, y + h * .345f, minOf(48f, h * .345f), PALE, width = 680f - x, font = SUIT)
            label(data.pilot(i), x, base, minOf(65f, h * .465f), WHITE, width = 548f - x)
            level(data.level(i), 566f, base, minOf(44f, h * .35f))
            val digits = minOf(56f, h * .409f)
            stat(true, data.health(i), data.healthMax(i), y + h * .425f, digits)
            stat(false, data.technique(i), data.techniqueMax(i), base, digits)
            energy(data.energy(i), y + h * .65f, digits)
        }
    }

    private companion object {
        val ASCII = (' '..'~').joinToString("")
        val SUIT = GameFont("suit", GameFont.Grid(ASCII, 32, 8, 16), capital = 12f, base = 14f, gap = 1, space = 5, stretch = 1.1f)
        val DIGITS = GameFont(
            "digits", GameFont.Grid("0123456789/:", 6, 10, 17),
            capital = 13f, base = 15f, steady = true, stretch = 1.06f, coloured = true,
        )
        const val DARK = 0xff081721.toInt()
        const val BLACK = 0xff06080b.toInt()
        const val WHITE = 0xffeeeeee.toInt()
        const val PALE = 0xffcdd4df.toInt()
        const val GOLD = 0xffe6d994.toInt()
        const val RULE = 0xff394054.toInt()
        const val BLUE = 0xff6ebde5.toInt()
        const val GREEN = 0xff82d65f.toInt()
        const val NAVY = 0xff1b2850.toInt()
        const val PINE = 0xff192f22.toInt()
        const val INDIGO = 0xf121395e.toInt()
        const val TEAL = 0xf113392f.toInt()
        const val STEEL = 0x80304a77.toInt()
        const val SAGE = 0x950b3d17.toInt()
    }
}
