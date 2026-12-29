// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Rogue Galaxy: the explored part of the map around the player with the marks the game puts on it, and the party. In a
 * fight each of them has the action gauge too, which is what the game itself shows only then.
 */
internal class RogueGalaxyGauges : GameGauges() {
    /** How many cells of the map there are from the player to the rim. */
    private var reach = NEAR

    /** North is up on the page's map, so with the map the compass can go too. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Party) + if (pictures.hasStreets) setOf(Item.Map, Item.Compass) else emptySet()

    override val bar = BarColours(NIGHT, PAPER, CYAN)

    /** The map, which is the first of the game's pictures in memory. */
    override val changing get() = GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame): Int = v[Field.Unexplored] + 1

    /** Cuts the faces and the map's marks out of the sheets the game has them on. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        textures["map"]?.let { put("map", it) }
        textures["faces"]?.let { sheet ->
            for (i in NAMES.indices) put("face${i + 1}", Bitmap.createBitmap(sheet, i % 5 * FACE, i / 5 * FACE, FACE, FACE))
        }
        textures["symbols"]?.let { sheet ->
            for (mark in Mark.entries) put(mark.name, Bitmap.createBitmap(sheet, mark.left, mark.top, mark.side, mark.side))
        }
    }

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        label(v.text(NAME_AT, NAME_SIZE), 40f, pick(68f, -52f), pick(42f, 50f), PAPER, bold = true, width = 760f)
        enlarged(pick(1f, 1.2f), RIGHT, 68f, toY = pick(68f, -52f)) {
            disc(RIGHT - 18, 54f, 21f, GOLD)
            label("Z", RIGHT - 18, 66f, 34f, NIGHT, Pen.CENTER, bold = true)
            label("%,d".format(java.util.Locale.ROOT, v[Field.Money]), RIGHT - 52, 68f, 42f, PAPER, Pen.RIGHT, bold = true, width = 350f)
        }
        val k = pick(1f, 1.3f)
        val x = pick(CX, 430f)
        val y = pick(CY, 416f)
        enlarged(k, CX, CY, x, y) { map(v) }
        val radius = RADIUS * k
        if (v[Field.Scene] != 0) onTap(x - radius, y - radius, 2 * radius, 2 * radius, holds = false) { reach = if (reach == NEAR) FAR else NEAR }
        for (i in 0 until PARTY) if (high) highMember(v, i, -24f + i * 312) else member(v, i, 104f + i * 228)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame) {
        disc(CX, CY, RADIUS + 6, EDGE)
        disc(CX, CY, RADIUS, DEEP)
        if (v[Field.Scene] == 0) {
            label("NO MAP OF THIS AREA", CX, CY + 12, 34f, DIM, Pen.CENTER, bold = true)
            return
        }
        val k = RADIUS / (reach * CELL)
        val east = v[Field.East]
        val north = v[Field.North]
        pictures.streets(canvas, CX, CY, RADIUS, east, north, k, CELL / PIXELS)
        // The first ones are the most important and are drawn on top.
        for (i in min(v[Field.Nearby], MARKS) - 1 downTo 0) {
            val value = v.values[Field.Points.ordinal + MARKS_AT + i]
            val mark = Mark.entries.getOrNull(value ushr 28) ?: continue
            val dx = ((value shl 4 shr 18) - east) * k
            val dy = (north - (value shl 18 shr 18)) * k
            // Only the goal waits on the rim, in its direction, while it is farther away.
            val scale = min(1f, (RADIUS - 20) / max(1f, hypot(dx, dy)))
            if (scale == 1f || mark == Mark.Goal) mark(mark, CX + dx * scale, CY + dy * scale)
        }
        arrow(v[Field.Facing])
        disc(CX, CY - RADIUS, 23f, EDGE)
        label("N", CX, CY - RADIUS + 11, 31f, PAPER, Pen.CENTER, bold = true)
        label(I18n.get("secondScreen.gauges.tapZoom"), 40f, 786f, 23f, DIM, bold = true, width = 300f)
    }

    private fun Pen.mark(mark: Mark, x: Float, y: Float) {
        val size = if (reach == NEAR) 42f else 28f
        if (picture(mark.name, x - size / 2, y - size / 2, size, size)) return
        disc(x, y, size * 0.36f, Pen.BLACK)
        disc(x, y, size * 0.29f, mark.color)
        if (mark != Mark.Goal) disc(x, y, size * 0.14f, Pen.BLACK)
    }

    private fun Pen.arrow(facing: Int) {
        canvas.save()
        canvas.rotate(facing.toFloat(), CX, CY)
        path.rewind()
        path.moveTo(CX, CY - 25)
        path.lineTo(CX + 17, CY + 18)
        path.lineTo(CX, CY + 9)
        path.lineTo(CX - 17, CY + 18)
        path.close()
        stroke(Pen.BLACK, 9f)
        canvas.drawPath(path, paint)
        fill(PAPER)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    // ---- The party ----

    private fun value(v: GamePanelFrame, index: Int, member: Member) =
        v.values[Field.Points.ordinal + index * Member.entries.size + member.ordinal]

    /** In a high page a card is narrower, because the map is larger, and has the values below the face. */
    private fun Pen.highMember(v: GamePanelFrame, index: Int, y: Float) {
        fun value(member: Member) = value(v, index, member)
        val who = value(Member.WHO)
        if (who == 0) return
        val down = value(Member.HEALTH) == 0
        val left = 858f
        val right = 1230f
        box(left, y, 392f, 292f, if (who == v[Field.Selected]) CYAN else EDGE, 18f)
        box(left + 4, y + 4, 384f, 284f, SLATE, 15f)
        face(who, left + 18, y + 18, down)
        val name = NAMES.getOrElse(who - 1) { "" }
        label(name, left + 166, y + 58, 38f, if (down) DIM else PAPER, bold = true, width = 206f)
        label("LV ${value(Member.LEVEL)}", left + 166, y + 108, 38f, PAPER, bold = true)
        if (down) label("DOWN", right, y + 108, 32f, RED, Pen.RIGHT, bold = true)
        if (v[Field.InFight] == 1) action(value(Member.ACTION), y + 130, left + 166, right, 20f)
        rows(v, index, left + 18, y + 160, right, 42f)
    }

    private fun Pen.face(who: Int, x: Float, y: Float, down: Boolean) {
        box(x, y, 132f, 132f, DEEP, 12f)
        if (!picture("face$who", x + 2, y + 2, 128f, 128f))
            label(NAMES.getOrElse(who - 1) { "" }.take(1), x + 66, y + 94, 80f, EDGE, Pen.CENTER, bold = true)
        if (down) box(x, y, 132f, 132f, SHADE, 12f)
    }

    private fun Pen.rows(v: GamePanelFrame, index: Int, x: Float, y: Float, right: Float, step: Float) {
        fun value(member: Member) = value(v, index, member)
        val health = value(Member.HEALTH)
        val most = value(Member.HEALTH_CAP)
        row("HP", x, y, right, health, most, if (health * 4 <= most) RED else ORANGE)
        row("AP", x, y + step, right, value(Member.ABILITY), value(Member.ABILITY_CAP), GREEN)
        row("EXP", x, y + 2 * step, right, value(Member.EXPERIENCE), value(Member.NEEDED), BLUE)
    }

    private fun Pen.member(v: GamePanelFrame, index: Int, y: Float) {
        fun value(member: Member) = value(v, index, member)
        val who = value(Member.WHO)
        if (who == 0) return
        val down = value(Member.HEALTH) == 0
        box(LEFT, y, RIGHT - LEFT, 216f, if (who == v[Field.Selected]) CYAN else EDGE, 18f)
        box(LEFT + 4, y + 4, RIGHT - LEFT - 8, 208f, SLATE, 15f)
        face(who, LEFT + 18, y + 18, down)
        val name = NAMES.getOrElse(who - 1) { "" }
        label("LV ${value(Member.LEVEL)}", LEFT + 84, y + 190, 34f, PAPER, Pen.CENTER, bold = true)

        label(name, BARS, y + 50, 36f, if (down) DIM else PAPER, bold = true, width = 230f)
        if (down) label("DOWN", RIGHT - 24, y + 50, 36f, RED, Pen.RIGHT, bold = true)
        rows(v, index, BARS, y + 68, RIGHT - 24, 38f)
        if (v[Field.InFight] == 1) action(value(Member.ACTION), y + 184, BARS, RIGHT - 24, 14f)
    }

    /** A value with its bar. One without a limit, such as the experience at the last level, has neither. */
    private fun Pen.row(caption: String, left: Float, y: Float, right: Float, value: Int, most: Int, color: Int) {
        label(caption, left, y + pick(24f, 27f), pick(25f, 29f), DIM, bold = true)
        val x = left + pick(62f, 70f)
        val text = "$value / $most"
        // In a high page there is room for a long one or for the bar.
        val alone = high && text.length > 13
        val w = pick(160f, 84f)
        val h = pick(18f, 22f)
        val size = pick(30f, 36f)
        if (!alone) box(x, y + 6, w, h, DEEP, 5f)
        if (most <= 0) {
            label("–", right, y + pick(26f, 29f), size, DIM, Pen.RIGHT, bold = true)
            return
        }
        // Something is to be seen of whatever is left.
        val filled = if (value <= 0) 0f else max(4f, w * min(value, most) / most)
        if (filled > 0 && !alone) box(x, y + 6, filled, h, color, min(5f, filled / 2))
        label(text, right, y + pick(26f, 29f), size, PAPER, Pen.RIGHT, bold = true, width = if (alone) right - x else pick(136f, 190f))
    }

    /** The gauge that attacks use up, in as many pieces as on the game's own screen. */
    private fun Pen.action(value: Int, y: Float, left: Float, right: Float, h: Float) {
        val w = (right - left - (PIECES - 1) * 6) / PIECES
        for (i in 0 until PIECES) {
            val x = left + i * (w + 6)
            val filled = w * (value.toFloat() * PIECES / FULL_ACTION - i).coerceIn(0f, 1f)
            box(x, y, w, h, DEEP, 4f)
            if (filled > 0) box(x, y, filled, h, CYAN, min(4f, filled / 2))
        }
    }

    /** What the game's map marks, as GamePanels::RogueMark has it, and where that is on its sheet of marks. */
    enum class Mark(val left: Int, val top: Int, val side: Int, val color: Int) {
        Goal(0, 18, 17, 0xffffe83a.toInt()),
        Transporter(0, 0, 18, 0xff35e8ee.toInt()),
        NewTransporter(18, 0, 18, 0xfff0605a.toInt()),
        Door(36, 0, 17, 0xfff09030.toInt()),
    }

    /** The values of each of the party: GamePanels::RogueMember. */
    enum class Member { WHO, LEVEL, HEALTH, HEALTH_CAP, ABILITY, ABILITY_CAP, EXPERIENCE, NEEDED, ACTION }

    companion object {
        const val PARTY = 3
        const val FULL_ACTION = 1000
        val NAME_AT = PARTY * Member.entries.size
        const val NAME_SIZE = 10
        val MARKS_AT = NAME_AT + NAME_SIZE
        private val MARKS = GamePanelFrame.POINT_COUNT - MARKS_AT

        /** What a cell of the map measures in the reading and in the picture. */
        const val CELL = 50f
        private const val PIXELS = 8

        private const val FACE = 48

        /** The middle of the map and its radius, before it is enlarged. */
        private const val CX = 334f
        private const val CY = 442f
        private const val RADIUS = 308f

        /** The cards in a page that is not high. */
        private const val LEFT = 676f
        private const val RIGHT = 1240f
        private const val BARS = LEFT + 172
        private const val NEAR = 12f
        private const val FAR = 30f
        private const val PIECES = 7

        private const val NIGHT = 0xff0e1428.toInt()
        private const val DEEP = 0xff080c1a.toInt()
        private const val SLATE = 0xff1b2442.toInt()
        private const val EDGE = 0xff3f4f86.toInt()
        private const val SHADE = 0xa0080c1a.toInt()
        private const val PAPER = 0xfff6f1e2.toInt()
        private const val DIM = 0xff9aa6c8.toInt()
        private const val CYAN = 0xff4fd9d6.toInt()
        private const val GOLD = 0xffe9bd55.toInt()
        private const val ORANGE = 0xfff3a03c.toInt()
        private const val RED = 0xfff0554d.toInt()
        private const val GREEN = 0xff7fd05a.toInt()
        private const val BLUE = 0xff5a9cf0.toInt()

        /** By the game's own numbers, from 1. */
        private val NAMES = listOf("JASTER", "KISALA", "SIMON", "STEVE", "DEEGO", "JUPIS", "LILIKA", "ZEGRAM", "HOODED MAN")
    }
}
