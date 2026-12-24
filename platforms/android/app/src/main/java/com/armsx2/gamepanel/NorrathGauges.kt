// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Champions of Norrath: the map with the quest below it, and beside it the game's own gauges, his skills on their wheel, and what
 * the game shows in its inventory only: the potions, the gold, the weight and what he has in his hands.
 */
internal class NorrathGauges : SnowblindGauges() {
    /** The pictures of the two things in his hands. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override fun stays(name: String): Boolean = name != "weapon" && name != "other"

    override val bar = BarColours(0xff26231a.toInt(), PALE, YELLOW)

    override fun draws(pictures: Pictures): Set<Item> =
        if ("map" in pictures) setOf(Item.Map, Item.Health, Item.Magic, Item.Rank) else setOf(Item.Health, Item.Magic, Item.Rank)

    override fun Pen.ground() {
        box(left, top - 80f, right - left, bottom - top + 80f, 0xff26241a.toInt(), 0f)
        picture("leather", left, top - 80f, right - left, bottom - top + 80f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val gap = grow(8f, 14f)
        val low = bottom - gap
        val from = top + gap
        val left = SPLIT - EDGE
        if (v[Field.Uncovered] != 0) {
            val quest = quest(0, left)
            // Before the first quest the map has all of the height.
            val mapLow = if (quest == null) low else low - quest.height - gap
            box(EDGE + 6f, from + 6f, left - 12f, mapLow - from - 12f, 0xe60d0b07.toInt(), 18f)
            map(v, EDGE + 10f, from + 10f, left - 20f, mapLow - from - 20f, 52f)
            title(EDGE + left / 2, from + 2f, 420f)
            rim(EDGE, from, left, mapLow - from)
            if (quest != null) quests(listOf(quest), EDGE, mapLow + gap, left, quest.height)
        } else {
            // An area without a map leaves its room to the quests.
            title(EDGE + left / 2, from + 2f, 420f)
            quests(List(QUESTS) { quest(it, left) }.filterNotNull(), EDGE, from + 78f, left, low - from - 78f)
        }

        val x = SPLIT + 12f
        val w = WIDTH - EDGE - x
        val status = status(v, x, from, w)
        val hands = grow(74f, 88f)
        val purse = grow(50f, 60f)
        val held = listOf(2 to "weapon", 3 to "other").filter { (row, _) -> word(row).isNotEmpty() }
        for ((i, hand) in held.withIndex()) hand(hand.first, hand.second, x, low - (held.size - i) * hands, w, hands)
        val purseTop = low - held.size * hands - purse - 2f
        purse(v, x, purseTop, w, purse)
        wheel(v, x, status, w, purseTop - status)
    }

    private fun Pen.title(x: Float, y: Float, w: Float) {
        val name = word(1)
        if (name.isEmpty()) return
        if (!picture("plate", x - w / 2, y, w, 66f)) box(x - w / 2, y, w, 60f, 0xff33290f.toInt(), 12f)
        write(name, x, y + 33f, 42f, YELLOW, CENTER, w - 70f)
    }

    // ---- The gauges ----

    /** His name above the game's own gauges, and their numbers below them. Returns where the next thing can begin. */
    private fun Pen.status(v: GamePanelFrame, x: Float, y: Float, w: Float): Float {
        val k = w / 148f
        write(word(0), x + 62f * k, y + 24f, 50f, PALE, CENTER, 330f)
        val from = y + 22f
        val drawn = picture("frame", x, from, 148f * k, 60f * k)
        if (!drawn) {
            box(x, from, w * .84f, 58f * k, 0xff4a4226.toInt(), 20f)
            disc(x + 126.5f * k, from + 30.5f * k, 21f * k, 0xff4a4226.toInt())
        }
        val bars = listOf(
            Bar("red", 19f, 8f, share(v[Field.Health], v[Field.Capacity]), 0xffd2552a.toInt()),
            Bar("green", 29f, 6f, share(v[Field.Experience], v[Field.ExperienceCap]), 0xff6ea03a.toInt()),
            Bar("blue", 37f, 8f, share(v[Field.Magic], v[Field.MagicCap]), 0xff7fb4d6.toInt()),
        )
        for (bar in bars) {
            val at = from + bar.y * k
            if (!drawn) box(x + 11f * k, at, 100f * k, bar.h * k, 0xff2a200c.toInt(), 6f)
            if (bar.share <= 0f) continue
            val width = 100f * bar.share
            if (!pictures.part(canvas, bar.name, 0, 0, width.toInt().coerceAtLeast(1), bar.h.toInt(), x + 11f * k, at, width * k, bar.h * k))
                box(x + 11f * k, at, width * k, bar.h * k, bar.color, 6f)
        }
        val cx = x + 126.5f * k
        val cy = from + 30.5f * k
        val learning = v[Field.Learning] != 0
        if (learning) {
            stroke(LEAF, 7f)
            canvas.drawCircle(cx, cy, 15f * k, paint)
        }
        write("${v[Field.Level]}", cx, cy, 58f, if (learning) LEAF else PALE, CENTER, 24f * k)
        if (learning) picture("levelup", cx - 30f, cy + 14f * k, 60f, 60f)

        val size = grow(46f, 54f)
        val first = from + 57f * k + size * .2f
        write("${v[Field.Health]}/${v[Field.Capacity]}", x + w * .25f, first, size, EMBER, CENTER, w * .46f)
        write("${v[Field.Magic]}/${v[Field.MagicCap]}", x + w * .74f, first, size, SKY, CENTER, w * .46f)
        if (v[Field.ExperienceCap] > 0) {
            val left = v[Field.ExperienceCap] - v[Field.Experience]
            write("${grouped(left)} to next level", x + w / 2, first + size * .94f, size * .97f, LEAF, CENTER, w)
        }

        val row = first + size * 1.42f
        val icon = grow(62f, 72f)
        val counts = listOf("health" to v[Field.HealthPotions], "mana" to v[Field.ManaPotions], "arrows" to v[Field.Reserve]).filter { it.second >= 0 }
        for ((i, count) in counts.withIndex()) {
            val at = x + w * i / counts.size
            if (!picture(count.first, at, row, icon, icon)) disc(at + icon / 2, row + icon / 2, icon * .3f, COUNT_COLOURS[i])
            write("${count.second}", at + icon + 2f, row + icon * .54f, 47f, if (count.second == 0) EMBER else PALE, room = w / counts.size - icon - 6f)
        }
        return row + icon
    }

    private class Bar(val name: String, val y: Float, val h: Float, val share: Float, val color: Int)

    /** The game's wheel of quick skills, with the buttons on the two that they cast. */
    private fun Pen.wheel(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val k = min(w / 150f, h / 160f)
        val cx = x + w / 2
        val cy = y + h / 2
        fun slot(i: Int) = (v.values[Field.Points.ordinal + i / 4] ushr i % 4 * 8) and 0xff
        for (i in 0 until SLOTS) {
            val angle = Math.toRadians(i * 45.0)
            val sx = cx + sin(angle).toFloat() * 60f * k
            val sy = cy - cos(angle).toFloat() * 60f * k
            disc(sx, sy, 15f * k, 0xa0100c06.toInt())
            val skill = slot(i)
            if (skill > 0 && !pictures.cell(canvas, "skills", skill, COLUMNS, 32, 32, sx - 16f * k, sy - 16f * k, 32f * k, 32f * k))
                disc(sx, sy, 13f * k, BRONZE)
        }
        picture("book", cx - 83f * k, cy - 82f * k, 166f * k, 164f * k)
        val buttons = v.values[Field.Points.ordinal + BUTTONS_AT]
        for (i in 0..1) {
            val place = (buttons ushr i * 16 and 0xff) - 1
            val button = BUTTONS.getOrNull(buttons ushr i * 16 + 8 and 0xff) ?: continue
            if (place !in 0 until SLOTS || slot(place) == 0) continue
            val angle = Math.toRadians(place * 45.0)
            val side = 21f * k
            val bx = cx + sin(angle).toFloat() * 31f * k
            val by = cy - cos(angle).toFloat() * 31f * k
            if (!picture(button, bx - side / 2, by - side / 2, side, side)) {
                stroke(if (i == 0) EMBER else LEAF, 5f)
                canvas.drawCircle(bx, by, side * .4f, paint)
            }
        }
    }

    // ---- What he carries ----

    /** A thing in his hand, lying on its side as the game's pictures of them are high and narrow. */
    private fun Pen.hand(row: Int, picture: String, x: Float, y: Float, w: Float, h: Float) {
        val name = word(row)
        val room = 130f
        box(x, y + 3f, w, h - 6f, 0x900d0b07.toInt(), 10f)
        canvas.save()
        canvas.rotate(90f, x + room / 2, y + h / 2)
        pictures.fitted(canvas, picture, x + room / 2 - (h - 12f) / 2, y + h / 2 - (room - 12f) / 2, h - 12f, room - 12f)
        canvas.restore()
        val rows = wrapped(name, 44f, w - room - 14f, 1).takeIf { it.first() == name } ?: wrapped(name, 37f, w - room - 14f, 2)
        for ((i, text) in rows.withIndex())
            write(text, x + room + 4f, y + h / 2 + (i - (rows.size - 1) / 2f) * 35f, if (rows.size == 1) 44f else 37f, PALE, room = w - room - 14f)
    }

    // ---- The map's marks ----

    override fun Pen.mark(mark: Mark, x: Float, y: Float, size: Float, turn: Float) {
        val (name, own) = MARK_PICTURES.getOrNull(mark.kind) ?: return
        canvas.save()
        // The arrows point to a side of the map, and the rest stands upright.
        canvas.rotate(own + if (name == "stairs") turn else 0f, x, y)
        if (!picture(name, x - size / 2, y - size / 2, size, size)) disc(x, y, size * .3f, if (mark.kind == 0) YELLOW else SKY)
        canvas.restore()
    }

    private companion object {
        const val WIDTH = GamePanelFit.WIDTH
        const val EDGE = 14f
        const val SPLIT = 846f

        const val SLOTS = 8
        const val COLUMNS = 8
        const val BUTTONS_AT = 2

        val BUTTONS = listOf("circle", "triangle", "square", "cross", "left", "right", "up", "down", "L1", "L2", "R1", "R2")

        /** The picture for each SnowMark, and how far it is turned. */
        val MARK_PICTURES = listOf(
            "crystal" to 0f, "portal" to 0f, "stairs" to 0f, "stairs" to 180f, "stairs" to 270f, "stairs" to 90f, "ladder" to 0f, "ladder" to 180f,
        )

        val COUNT_COLOURS = listOf(EMBER, SKY, BRONZE)
    }
}
