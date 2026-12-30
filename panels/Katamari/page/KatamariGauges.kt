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

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Size, Item.Goal)

    override val bar = BarColours(MINT, LEAF, GRAPE)

    override fun Pen.ground() {
        canvas.drawColor(MINT)
        for (row in floor(top / 74).toInt()..(bottom / 74).toInt()) {
            for (column in floor(left / 74).toInt() - 1..(right / 74).toInt())
                disc(column * 74f + (row and 1) * 37f, row * 74f, 5f, 0x65ffffff)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) = drawPanel(KatamariFrame(v))

    private fun Pen.drawPanel(v: KatamariFrame) {
        enlarged(pick(1f, 1.24f), 337f, 392f, pick(337f, 404f), pick(392f, 385f)) { nearby(v) }
        onTap(left, top, pick(660f, 796f) - left, bottom - top) { range = (range + 1) % 3 }
        val mm = v.diameter / 100 // from hundredths of a millimetre
        // In whole millimetres, as the game gives the size.
        val grown = mm - v.startDiameter / 100
        if (high) highCard(v, mm, grown) else card(v, mm, grown)
    }

    private fun Pen.nearby(v: KatamariFrame) {
        val radius = 5 shl range // in diameters of the ball
        title("NEARBY", 224f, 25f, 37f, LEAF)
        disc(337f, 392f, 306f, LEAF)
        disc(337f, 392f, 298f, PAPER)
        disc(337f, 392f, 277f, 0xffe4f2ac.toInt())
        disc(337f, 392f, 200f, PAPER)
        disc(337f, 392f, 130f, 0xfffbe590.toInt())
        val scale = 273f / (radius * 100)
        for (i in v.nearby - 1 downTo 0) {
            val x = v.right(i) * scale
            val y = v.down(i) * scale
            if (x * x + y * y > 273f * 273f) continue
            disc(337 + x, 392 + y, 13f, PAPER)
            disc(337 + x, 392 + y, 10f, GRAPE)
        }
        flower(337f, 392f, 22f)
        label(I18n.get("secondScreen.gauges.tapZoom") + "   ·   $radius× DIAMETER", 337f, 757f, 27f, LEAF, Pen.CENTER,
            bold = true, width = 600f)
    }

    private fun Pen.card(v: KatamariFrame, mm: Int, grown: Int) {
        box(667f, 65f, 568f, 658f, 0xff60b899.toInt(), 65f)
        box(667f, 52f, 568f, 658f, PAPER, 65f)
        title("KATAMARI", 736f, 113f, 35f, GRAPE)
        flower(1143f, 130f, 34f)
        label(length(mm), 720f, 289f, 84f, LEAF, bold = true, width = 475f)
        for (i in 0..9) box(721f + i * 46f, 329f, 40f, 25f, if (i < mm % 10) PETALS[i % 6] else 0xffe3dbbe.toInt(), 12f)
        label("TO NEXT CENTIMETRE", 722f, 399f, 28f, LEAF, bold = true)
        line(721f, 443f, 1180f, 443f, 0xffe3dbbe.toInt(), 4f)
        title("GROWTH", 725f, 485f, 27f, GRAPE)
        label(growth(grown), 717f, 613f, 66f, LEAF, bold = true, width = 475f)
        label("THIS LEVEL", 725f, 662f, 27f, LEAF, bold = true)
        goal(v)?.let { label("GOAL   $it", 1180f, 662f, 27f, GRAPE, Pen.RIGHT, bold = true) }
    }

    /** The card of a high page is narrower, because the map is larger, and has the sizes in two rows each. */
    private fun Pen.highCard(v: KatamariFrame, mm: Int, grown: Int) {
        box(808f, -85f, 448f, 986f, 0xff60b899.toInt(), 65f)
        box(808f, -98f, 448f, 986f, PAPER, 65f)
        title("KATAMARI", 846f, -52f, 37f, GRAPE)
        flower(1200f, -28f, 34f)
        inTwoRows(length(mm), 138f, 128f, 136f)
        for (i in 0..9) box(844f + i * 38.5f, 322f, 33f, 30f, if (i < mm % 10) PETALS[i % 6] else 0xffe3dbbe.toInt(), 12f)
        label("TO NEXT CENTIMETRE", 844f, 402f, 35f, LEAF, bold = true, width = 380f)
        line(844f, 450f, 1220f, 450f, 0xffe3dbbe.toInt(), 4f)
        title("GROWTH", 846f, 492f, 34f, GRAPE)
        inTwoRows(growth(grown), 640f, 104f, 108f)
        label("THIS LEVEL", 844f, 798f, 35f, LEAF, bold = true)
        goal(v)?.let {
            label("GOAL", 844f, 858f, 35f, GRAPE, bold = true)
            label(it, 1220f, 858f, 48f, GRAPE, Pen.RIGHT, bold = true, width = 260f)
        }
    }

    /** A size with its larger unit in the first row and the smaller one in the second. */
    private fun Pen.inTwoRows(length: String, y: Float, size: Float, row: Float) {
        val cut = length.indexOf(' ', length.indexOf(' ') + 1)
        label(length.take(cut), 840f, y, size, LEAF, bold = true, width = 384f)
        label(length.drop(cut + 1), 840f, y + row, size, LEAF, bold = true, width = 384f)
    }

    private fun growth(mm: Int) = (if (mm < 0) "−" else "+") + length(abs(mm))

    /** The size that the level asks for, in whole centimetres, or null without one. */
    private fun goal(v: KatamariFrame): String? {
        val cm = v.goalDiameter / 1000
        return if (cm <= 0) null else if (cm < 100) "$cm cm" else length(cm * 10)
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
