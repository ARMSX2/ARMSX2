// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The buttons and the stick of the pad as signs, for pages that say what to press.

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import java.util.Locale

private const val RIM = 0xffa79b97.toInt()
private val SHOULDERS = setOf("l1", "l2", "l3", "r1", "r2", "r3", "select", "start")
private val SIDES = listOf(0f to -1f, 0f to 1f, 1f to 0f, -1f to 0f)

/** Whether the button's sign is wider than it is high. */
internal fun isShoulder(name: String): Boolean = name in SHOULDERS

/** A button of the pad, [size] high: the game's own picture where there is one of this name, or a plain sign. */
internal fun Pen.padButton(name: String, x: Float, y: Float, size: Float) {
    val wide = if (isShoulder(name)) size * 1.46f else size
    if (picture(name, x, y, wide, size)) return
    val r = size / 2
    if (isShoulder(name)) {
        box(x, y + 2f, wide, size - 4f, 0xff5b5b5b.toInt(), 6f)
        label(name.uppercase(Locale.US), x + wide / 2, y + r + size * .24f, size * .66f, INK, CENTER, bold = true, width = wide - 6f)
        return
    }
    disc(x + r, y + r, r, 0xff5b5b5b.toInt())
    disc(x + r, y + r, r * .9f, 0xff242126.toInt())
    val s = r * .5f
    val width = size * .09f
    when (name) {
        "square" -> {
            stroke(0xffd070c8.toInt(), width)
            canvas.drawRoundRect(x + r - s, y + r - s, x + r + s, y + r + s, 1f, 1f, paint)
        }
        "circle" -> {
            stroke(0xfff0605c.toInt(), width)
            canvas.drawCircle(x + r, y + r, s * 1.1f, paint)
        }
        "triangle" -> {
            path.rewind()
            path.moveTo(x + r, y + r - s * 1.2f)
            path.lineTo(x + r + s * 1.15f, y + r + s * .8f)
            path.lineTo(x + r - s * 1.15f, y + r + s * .8f)
            path.close()
            stroke(0xff4fe39b.toInt(), width)
            canvas.drawPath(path, paint)
        }
        "cross" -> {
            line(x + r - s, y + r - s, x + r + s, y + r + s, 0xff7ea6ff.toInt(), width)
            line(x + r - s, y + r + s, x + r + s, y + r - s, 0xff7ea6ff.toInt(), width)
        }
        "up" -> arrow(x + r, y + r, s, 0f, -1f)
        "down" -> arrow(x + r, y + r, s, 0f, 1f)
        "right" -> arrow(x + r, y + r, s, 1f, 0f)
        "left" -> arrow(x + r, y + r, s, -1f, 0f)
    }
}

/** The left stick, pushed to where [dx] and [dy] point, or to any side. */
internal fun Pen.padStick(x: Float, y: Float, size: Float, dx: Float, dy: Float) {
    val r = size * .4f
    stroke(RIM, 3f)
    canvas.drawCircle(x, y, r, paint)
    if (dx == 0f && dy == 0f) {
        for ((ax, ay) in SIDES) arrow(x + ax * r * .56f, y + ay * r * .56f, r * .34f, ax, ay)
        return
    }
    line(x - dx * r * .5f, y - dy * r * .5f, x + dx * r * .2f, y + dy * r * .2f, INK, 5f)
    arrow(x + dx * r * .36f, y + dy * r * .36f, r * .6f, dx, dy)
}

private fun Pen.arrow(x: Float, y: Float, size: Float, dx: Float, dy: Float) {
    path.rewind()
    path.moveTo(x + dx * size * .8f, y + dy * size * .8f)
    path.lineTo(x - dx * size * .4f - dy * size, y - dy * size * .4f - dx * size)
    path.lineTo(x - dx * size * .4f + dy * size, y - dy * size * .4f + dx * size)
    path.close()
    fill(INK)
    canvas.drawPath(path, paint)
}
