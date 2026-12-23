// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.i18n.I18n
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.sin

/** Katamari Damacy: the ball's size, how much it has grown in this level, and what lies around it, ahead of the camera up. */
internal class KatamariGauges : GameGauges() {
    private var range = 1

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (x >= 660) return false
        range = (range + 1) % 3
        return true
    }

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Size, Item.Goal)

    override val bar = BarColours(MINT, LEAF, GRAPE)

    override fun Pen.ground() {
        canvas.drawColor(MINT)
        for (row in floor(top / 74).toInt()..(bottom / 74).toInt()) {
            for (column in floor(left / 74).toInt() - 1..(right / 74).toInt())
                disc(column * 74f + (row and 1) * 37f, row * 74f, 5f, 0x65ffffff)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val radius = 5 shl range // in diameters of the ball
        val size = v[Field.Diameter] // in hundredths of a millimetre
        val mm = size / 100
        title("NEARBY", 224f, 25f, 37f, LEAF)
        disc(337f, 392f, 306f, LEAF)
        disc(337f, 392f, 298f, PAPER)
        disc(337f, 392f, 277f, 0xffe4f2ac.toInt())
        disc(337f, 392f, 200f, PAPER)
        disc(337f, 392f, 130f, 0xfffbe590.toInt())
        val scale = 273f / (radius * 100)
        for (i in v[Field.Nearby] - 1 downTo 0) {
            val x = v.pointX(i) * scale
            val y = v.pointY(i) * scale
            if (x * x + y * y > 273f * 273f) continue
            disc(337 + x, 392 + y, 13f, PAPER)
            disc(337 + x, 392 + y, 10f, GRAPE)
        }
        flower(337f, 392f, 22f)
        label(I18n.get("secondScreen.gauges.tapZoom") + "   ·   $radius× DIAMETER", 337f, 757f, 27f, LEAF, Pen.CENTER,
            bold = true, width = 600f)

        box(667f, 65f, 568f, 658f, 0xff60b899.toInt(), 65f)
        box(667f, 52f, 568f, 658f, PAPER, 65f)
        title("KATAMARI", 736f, 113f, 35f, GRAPE)
        flower(1143f, 130f, 34f)
        label(length(mm), 720f, 289f, 84f, LEAF, bold = true, width = 475f)
        for (i in 0..9) box(721f + i * 46f, 329f, 40f, 25f, if (i < mm % 10) PETALS[i % 6] else 0xffe3dbbe.toInt(), 12f)
        label("TO NEXT CENTIMETRE", 722f, 399f, 28f, LEAF, bold = true)
        line(721f, 443f, 1180f, 443f, 0xffe3dbbe.toInt(), 4f)
        title("GROWTH", 725f, 485f, 27f, GRAPE)
        // In whole millimetres, as the game gives the size.
        val grown = mm - v[Field.StartDiameter] / 100
        val amount = abs(grown)
        label((if (grown < 0) "−" else "+") + length(abs(grown)), 717f, 613f, 66f, LEAF, bold = true, width = 475f)
        label("THIS LEVEL", 725f, 662f, 27f, LEAF, bold = true)
        // Levels ask for whole centimetres.
        val goal = v[Field.GoalDiameter] / 1000
        if (goal > 0) label("GOAL   " + if (goal < 100) "$goal cm" else length(goal * 10), 1180f, 662f, 27f, GRAPE, Pen.RIGHT, bold = true)
    }

    private fun length(mm: Int) = if (mm < 1000) "${mm / 10} cm ${mm % 10} mm" else "${mm / 1000} m ${mm / 10 % 100} cm"

    private fun Pen.title(s: String, x: Float, y: Float, step: Float, color: Int) {
        if (!pictures.text(canvas, LETTERS, s, x, y, step, step * 1.31f, color)) label(s, x, y + step * 1.16f, step * 1.3f, color, bold = true)
    }

    private fun Pen.flower(x: Float, y: Float, radius: Float) {
        for (i in 0..11) {
            val angle = (i * PI / 6).toFloat()
            disc(x + cos(angle) * radius, y + sin(angle) * radius, radius * .43f, PETALS[i % 6])
        }
        disc(x, y, radius * .84f, 0xfffff5a0.toInt())
        disc(x, y, radius * .53f, 0xfffe814a.toInt())
    }

    private companion object {
        const val MINT = 0xffa1e7ca.toInt()
        const val LEAF = 0xff165455.toInt()
        const val GRAPE = 0xff673989.toInt()
        const val PAPER = 0xfffff7da.toInt()
        val PETALS = intArrayOf(0xfffa576e.toInt(), 0xfff4bb28.toInt(), 0xff82d541.toInt(), 0xff00b9c7.toInt(),
            0xff8c67cb.toInt(), 0xffe3479c.toInt())
        val LETTERS = Sheet("letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", 16, 16, 21, rowHeight = 26, top = 5)
    }
}
