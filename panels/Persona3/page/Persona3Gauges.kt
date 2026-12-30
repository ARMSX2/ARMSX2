// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/** Persona 3 FES. Portraits and the two rows of numbers follow the battle display. */
internal class Persona3Gauges : GameGauges() {
    override val bar = BarColours(MIDNIGHT, ICE, CYAN)
    override fun draws(pictures: Pictures) = setOf(Item.Party)

    override fun Pen.ground() {
        canvas.drawColor(MIDNIGHT)
        for (i in -12..12) {
            val y = i * 112f
            line(left, y - left * .46f, right, y - right * .46f, 0x55204893, 46f)
            line(left, y - left * .46f + 29f, right, y - right * .46f + 29f, 0x554777c0, 3f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = Persona3Frame(v)
        val count = data.members.coerceIn(1, Persona3Frame.PARTY)
        val step = (at(780f) - at(20f)) / count
        for (row in 0 until count) {
            val y = at(20f) + row * step
            val active = data.selected == row
            val name = buildString {
                for (j in 0 until Persona3Frame.LETTERS) {
                    val c = data.letter(row, j)
                    if (c == 0) break
                    append(c.toChar())
                }
            }.ifEmpty { if (row == 0) "Leader" else "Ally" }
            val h = step - 14f * tall
            val solo = count == 1
            val mid = y + step / 2
            box(26f, mid - h / 2, 1228f, h, if (active) FOCUS else PANEL, 0f)
            val width = if (solo) 448f else 324f
            val height = min(h, width * 1.27f)
            val x = 26f + width / 2
            slash(26f, mid - h / 2, width, h, h * .24f, if (active) BLUE else SHADOW)
            portrait(row, name, x, mid, width, height, active)
            val spread = min(h * .245f, 146f * tall)
            gauge(true, mid - spread, spread, data.health(row), data.maxHealth(row), solo)
            gauge(false, mid + spread, spread, data.spirit(row), data.maxSpirit(row), solo)
        }
    }

    private fun Pen.slash(x: Float, y: Float, width: Float, h: Float, cut: Float, color: Int) {
        path.rewind()
        path.moveTo(x + cut, y)
        path.lineTo(x + width + cut, y)
        path.lineTo(x + width, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.portrait(index: Int, name: String, x: Float, mid: Float, w: Float, h: Float, active: Boolean) {
        val caption = min(h * .23f, w * .235f)
        val size = min(h - caption, w * .87f)
        val cy = mid - caption * .42f
        val rim = if (active) CYAN else EDGE
        disc(x, cy, size * .49f, rim)
        disc(x, cy, size * .46f, if (active) SKY else NIGHT)
        disc(x, cy, size * .39f, if (active) BLUE else SHADOW)
        val width = size * 91f / 94f
        if (!pictures.part(canvas, "face$index", 2, 2, 93, 96, x - width / 2, cy - size / 2, width, size)) {
            label("0${index + 1}", x, cy + size * .15f, size * .42f, ICE, CENTER, bold = true)
        }
        val base = cy + size / 2
        slash(x - w * .45f, base - caption * .12f, w * .84f, caption, w * .08f, if (active) CYAN else BLUE)
        label(name, x, base + caption * .63f, caption * .78f, if (active) MIDNIGHT else ICE, CENTER,
            bold = true, width = w * .76f)
    }

    private fun Pen.gauge(hp: Boolean, y: Float, spread: Float, value: Int, max: Int, solo: Boolean) {
        val color = if (hp) APRICOT else VIOLET
        val size = min(spread * 1.69f, if (solo) 166f else 102f)
        val start = if (solo) 540f else 390f
        val end = if (solo) 1220f else 1052f
        val offset = if (solo) 205f else 0f
        val center = if (solo) y - size * .16f else y
        val caption = min(size * .63f, 70f)
        label(if (hp) "HP" else "SP", start, center + caption * .36f, caption, color, bold = true)
        val numberEnd = end - offset
        val numberWidth = if (solo) 342f else 215f
        number(value.toString(), numberEnd, center, size, numberWidth)
        val maximum = min(size * .63f, if (solo) 84f else 62f)
        label("/ $max", 1220f, center + maximum * .36f, maximum, ICE, RIGHT, bold = true,
            width = 1220f - numberEnd - 12f)

        val x = if (solo) start else 496f
        val w = if (solo) 665f else 300f
        val middle = if (solo) y + size * .48f else y
        val thickness = min(spread * .57f, 48f)
        val cut = thickness * .45f
        val top = middle - thickness / 2
        slash(x - 5f, top - 5f, w + 10f, thickness + 10f, cut, EDGE)
        slash(x, top, w, thickness, cut, TRACK)
        if (value > 0 && max > 0) {
            val fill = w * value / max
            slash(x, top, fill, thickness, cut, color)
            slash(x + cut * .78f, top, fill, thickness * .22f, cut * .22f, 0x7fffffff)
        }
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
        const val MIDNIGHT = 0xff07112e.toInt()
        const val NIGHT = 0xff133570.toInt()
        const val SHADOW = 0xff10285a.toInt()
        const val PANEL = 0xea101d35.toInt()
        const val FOCUS = 0xf0193a65.toInt()
        const val SKY = 0xff08adf2.toInt()
        const val BLUE = 0xff1551a6.toInt()
        const val TRACK = 0xff22292e.toInt()
        const val EDGE = 0xff82a4c0.toInt()
        const val CYAN = 0xff71eaff.toInt()
        const val ICE = 0xffdaefff.toInt()
        const val APRICOT = 0xffffc58c.toInt()
        const val VIOLET = 0xffb09bff.toInt()
    }
}
