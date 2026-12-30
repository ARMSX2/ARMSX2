// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/** Only the opponents on the field appear here. The narrator's sprite comes from the battle help window. */
internal class Persona3Gauges : GameGauges() {
    override val bar = BarColours(NAVY, ICE, CYAN)
    override val gameFont = GameFont(
        "type", GameFont.Grid(('!'..'~').joinToString(""), 16, 34, 34),
        capital = 17f, base = 28f, gap = 2, space = 8, steady = true, narrowest = .65f,
    )
    override fun draws(pictures: Pictures) = setOf(Item.Party)

    override fun Pen.ground() {
        fill(BLUE)
        paint.shader = LinearGradient(0f, top, 0f, bottom, SKY, BLUE, Shader.TileMode.CLAMP)
        canvas.drawPaint(paint)
        paint.shader = null
        fill(0xff8dcaff.toInt())
        canvas.drawCircle(1080f, at(210f), 364f, paint)
        stroke(ICE, 2f)
        for (radius in listOf(402f, 434f)) canvas.drawCircle(1080f, at(210f), radius, paint)
        stroke(0xff37b6fa.toInt(), 38f)
        canvas.drawCircle(12f, at(922f), 340f * tall, paint)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = Persona3Frame(v)
        val slots = (0 until Persona3Frame.TARGETS).filter { data.targets and (1 shl it) != 0 }
        val names = slots.map { data.enemy(it).ifBlank { "Shadow" } }
        val mixed = names.distinct().size > 1
        val title = when {
            slots.isEmpty() -> "Party status"
            mixed -> "Shadows"
            else -> names.first()
        }
        val standing = slots.count { data.down and (1 shl it) == 0 }

        navigator(data)
        label("ANALYSIS", 36f, at(78f), 82f, ICE, width = 396f)
        if (slots.isNotEmpty())
            label("$standing / ${slots.size} up", 645f, at(76f), 38f, ICE, RIGHT, width = 180f)
        line(48f, at(96f), 693f, at(96f), ICE, 4f)
        label(title, 35f, at(188f), 102f, NAVY, width = 624f)
        when {
            slots.isEmpty() -> {
                disc(140f, at(340f), 78f, CYAN)
                label("?", 140f, at(340f) + 41f, 118f, NAVY, CENTER)
                label("No target", 250f, at(363f), 64f, ICE, width = 396f)
            }
            mixed -> enemyList(data, slots, names)
            else -> markers(data, slots)
        }
        line(38f, at(450f), 630f, at(450f), ICE, 3f)
        label("Weakness", 42f, at(534f), 56f, ICE, width = 310f)
        tab(380f, at(512f), 230f, 64f, NAVY)
        label("Unknown", 503f, at(512f) + 16f, 44f, YELLOW, CENTER, width = 201f)

        party(data)
    }

    private fun Pen.navigator(data: Persona3Frame) {
        val end = at(624f)
        val size = min(756f, end - top)
        val loaded = data.navigator != 0 &&
            pictures.part(canvas, "navigator", 1, 0, 117, 128, 672f, end - size, size * .90625f, size)
        if (!loaded) {
            // The game may release the help sprite while the party is still up.
            val active = data.selected
            val side = 372f
            val y = at(281f)
            disc(977f, y, 218f, NAVY)
            if (active !in 0 until data.members || !pictures.part(canvas, "face$active", 2, 2, 93, 96,
                    977f - side / 2, y - side / 2, side, side))
                label("?", 977f, y + 82f, 240f, CYAN, CENTER)
        }
        val tag = if (loaded) data.operatorName.ifBlank { "Support" } else "Party"
        tab(940f, at(603f), 275f, 52f, CYAN)
        label(tag, 1087f, at(603f) + 15f, 43f, NAVY, CENTER, width = 248f)
    }

    private fun Pen.markers(data: Persona3Frame, slots: List<Int>) {
        val y = at(329f)
        path.rewind()
        path.moveTo(22f, y)
        path.quadTo(349f, y + 139f, 676f, y)
        path.quadTo(349f, y + 166f, 22f, y)
        fill(NAVY)
        canvas.drawPath(path, paint)
        val step = min(210f, 630f / slots.size)
        val radius = min(80f, step * .46f)
        slots.forEachIndexed { i, slot ->
            val x = 349f + (i - (slots.size - 1) * .5f) * step
            val down = data.down and (1 shl slot) != 0
            disc(x, y, radius, if (down) NAVY else CYAN)
            label(('A' + slot).toString(), x, y, radius * .95f, if (down) ICE else NAVY, CENTER)
            label(if (down) "DOWN" else "Standing", x, y + radius * .53f, radius * .43f,
                if (down) YELLOW else NAVY, CENTER, width = radius * 1.66f)
        }
    }

    private fun Pen.enemyList(data: Persona3Frame, slots: List<Int>, names: List<String>) {
        val step = min(76f, 212f / slots.size)
        slots.forEachIndexed { i, slot ->
            val y = at(335f + (i - (slots.size - 1) * .5f) * step)
            val down = data.down and (1 shl slot) != 0
            val size = maxOf(32f, step * .79f)
            disc(49f, y, step * .47f, if (down) NAVY else CYAN)
            label(('A' + slot).toString(), 49f, y + size * .32f, size, if (down) ICE else NAVY, CENTER)
            val long = names[i].length > 12
            label(names[i], 86f, y + size * .32f, size, NAVY, width = if (long) 496f else 402f)
            val status = if (down) "DOWN" else if (long) "UP" else "Standing"
            label(status, 678f, y + size * .32f, if (long) 27f else size, if (down) YELLOW else ICE,
                RIGHT, width = if (long) 90f else 180f)
        }
    }

    private fun Pen.tab(x: Float, y: Float, width: Float, height: Float, color: Int) {
        path.rewind()
        path.moveTo(x + 26f, y - height / 2)
        path.lineTo(x + width + 26f, y - height / 2)
        path.lineTo(x + width, y + height / 2)
        path.lineTo(x, y + height / 2)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.party(data: Persona3Frame) {
        val count = data.members.coerceIn(1, Persona3Frame.PARTY)
        val step = 1264f / count
        box(4f, at(625f), 1272f, 171f * tall, NAVY, 9f)
        for (row in 0 until count) {
            val active = row == data.selected
            val start = 8f + row * step
            val end = start + step - 14f
            val size = min(125f, step * .27f)
            val cy = at(708f)
            val x = start + 8f + size / 2
            val name = buildString {
                for (j in 0 until Persona3Frame.LETTERS) {
                    val c = data.letter(row, j)
                    if (c == 0) break
                    append(c.toChar())
                }
            }.ifEmpty { if (row == 0) "Leader" else "Ally" }
            if (active) box(start, at(629f), step, 163f * tall, FOCUS, 6f)
            if (row > 0) line(start, at(645f), start, at(777f), 0x7039b8ff, 2f)
            disc(x, cy, size * .49f, if (active) CYAN else BLUE)
            if (!pictures.part(canvas, "face$row", 2, 2, 93, 96, x - size / 2, cy - size / 2, size, size))
                label("0${row + 1}", x, cy + size * .15f, size * .42f, ICE, CENTER)
            val text = start + size + 16f
            label(name, text, at(663f), 36f, if (active) CYAN else ICE, width = end - text)
            meter(true, text, end, at(696f), data.health(row), data.maxHealth(row))
            meter(false, text, end, at(751f), data.spirit(row), data.maxSpirit(row))
        }
    }

    private fun Pen.meter(hp: Boolean, x: Float, end: Float, y: Float, value: Int, max: Int) {
        val width = end - x
        val ink = if (hp) APRICOT else VIOLET
        val size = min(44f, width * .17f)
        label(if (hp) "HP" else "SP", x, y + 10f, 28f, ink, width = 45f)
        number(value.toString(), end - 88f, y, size, width - 136f)
        label("/ $max", end, y + 10f, 32f, ICE, RIGHT, width = 82f)
        box(x, y + 20f, width, 8f, TRACK, 0f)
        if (max > 0 && value > 0) box(x, y + 20f, width * value / max, 8f, ink, 0f)
    }

    private fun Pen.number(text: String, end: Float, y: Float, size: Float, width: Float) {
        if (pictures.widthOf("digits") == null) {
            label(text, end, y + size * .36f, size, ICE, RIGHT, bold = true, width = width)
            return
        }
        val step = min(width / 3, size * .79f)
        text.forEachIndexed { i, c ->
            val digit = c - '0'
            val x = 1 + digit % 7 * 18
            val top = 2 + digit / 7 * 18
            pictures.part(canvas, "digits", x, top, x + 18, top + 17, end - (text.length - i) * step,
                y - size * .5f, step, size)
        }
    }

    private companion object {
        const val NAVY = 0xff0d1945.toInt()
        const val FOCUS = 0xff174087.toInt()
        const val BLUE = 0xff315fd4.toInt()
        const val SKY = 0xff538ffd.toInt()
        const val TRACK = 0xff444d74.toInt()
        const val CYAN = 0xff46f1ff.toInt()
        const val ICE = 0xfff8fbff.toInt()
        const val YELLOW = 0xffffdf31.toInt()
        const val APRICOT = 0xffffc58c.toInt()
        const val VIOLET = 0xffbdacff.toInt()
    }
}
