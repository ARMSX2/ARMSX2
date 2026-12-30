// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/**
 * Mortal Kombat: Shaolin Monks: what the player can do, by button, which the game shows only in its menu: the special moves
 * and combos he has and what the others cost. A tap turns to the map of the room and the fatalities he has found. Above are
 * his gauges. The letters, frames and signs are the game's own. Two players share each page, and the map is a third one.
 *
 * The rows are as high as the screen allows, for they are read at a glance during a fight.
 */
internal class ShaolinMonksGauges : GameGauges() {
    /** A picture that is cut out of one of the game's. White becomes [color] in it and black stays. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int, val color: Int = INK or 0xffffff)

    /** The left edge of some letters lies in the cell of the one before, and would count as part of that one. */
    override fun recolour(name: String, pixels: IntArray) {
        val (across, width, height) = when (name) {
            BIG.name -> Triple(256, BIG.width, BIG.height)
            SMALL.name -> Triple(128, SMALL.width, SMALL.height)
            else -> return
        }
        for (y in 0..across - height step height) for (x in width - 1 until across step width) {
            val column = List(height) { (y + it) * across + x }
            if (column.all { pixels[it - 1] ushr 24 < FAINT }) for (i in column) pixels[i] = 0
        }
    }

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for (name in WHOLE) textures[name]?.let { put(name, it) }
        for ((name, cut) in CUTS) textures[cut.from]?.let { put(name, cut(it, cut)) }
    }

    private fun cut(from: Bitmap, cut: Cut): Bitmap {
        val pixels = IntArray(cut.w * cut.h)
        from.getPixels(pixels, 0, cut.w, cut.x, cut.y, cut.w, cut.h)
        for (i in pixels.indices) {
            var colour = pixels[i] and 0xff000000.toInt()
            for (shift in intArrayOf(0, 8, 16)) colour = colour or ((pixels[i] ushr shift and 255) * (cut.color ushr shift and 255) / 255 shl shift)
            pixels[i] = colour
        }
        return Bitmap.createBitmap(pixels, cut.w, cut.h, Bitmap.Config.ARGB_8888)
    }

    override val ofScene: Int get() = ROOM_PART
    override fun stays(name: String): Boolean = name != ROOM

    // The next room's map comes within moments. Until then the page stays as it is, without marks on the old map.
    override fun beside(scene: Int, other: Int): Boolean = true

    override val bar = BarColours(GROUND, INK, BRASS)

    /** When the readings began, or -1 before that. */
    private var since = -1L

    /** Whether the names of the moves may still be loading, which come with the first of the game's pictures. */
    private var waiting = true

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (since < 0) since = now
        val before = waiting
        waiting = now - since < WAIT_MS
        return waiting != before
    }

    override fun reset() {
        since = -1L
        waiting = true
    }

    private var numbers: FloatArray? = null
    private var list = emptyList<MonksMove>()

    /** The rows of the picture [MOVES]. */
    private fun moveList(from: FloatArray?): List<MonksMove> {
        if (from !== numbers) {
            numbers = from
            list = List((from?.size ?: 0) / MonksMove.SIZE) { MonksMove(IntArray(MonksMove.SIZE) { i -> from!![it * MonksMove.SIZE + i].toRawBits() }) }
        }
        return list
    }

    /** Whether there is a page to see: with the names of the moves, or without them when they do not come. */
    internal fun ready(hasMoves: Boolean): Boolean = hasMoves || !waiting

    override fun draws(pictures: Pictures): Set<Item> =
        if (ready(MOVES in pictures)) setOf(Item.Health, Item.Energy, Item.Rage, Item.HeroPoints) else emptySet()

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    /** Which page is up, counted on by each tap. */
    private var turned = 0

    /** The number of the page that is up, from 0. */
    internal fun page(players: Int): Int = turned % PAGES[players - 1].size

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = ShaolinMonksFrame(v)
        if (!ready(MOVES in pictures)) return
        val moves = moveList(pictures.numbers(MOVES))
        val players = panel.members.coerceIn(1, 2)
        val fighters = List(players) { MonksFighter(v, it) }
        val page = page(players)
        val names = PAGES[players - 1]
        onTap(left, top, right - left, bottom - top) { turned++ }
        val y = top + 6f
        if (players == 1) {
            gauges(v, fighters[0], 6f, y, 2.15f, false)
            text(SMALL, "EXP: ${fighters[0].experience}", 1052f, y + 8f, 42f, YELLOW, RIGHT, 280f)
        } else {
            gauges(v, fighters[0], 6f, y, 1.5f, false)
            gauges(v, fighters[1], 1274f, y, 1.5f, true)
        }
        // Where the next page is. A tap anywhere will do.
        val buttonX = if (players == 1) 1072f else 545f
        frame(buttonX, y + 6f, if (players == 1) 198f else 190f, 118f)
        text(BIG, names[(page + 1) % names.size], buttonX + if (players == 1) 99f else 95f, y + 42f, 46f, YELLOW, CENTER, 160f)

        val from = y + HEADER
        val height = bottom - 10f - from
        val room = 1280f / players
        for ((i, fighter) in fighters.withIndex()) {
            val mine = moves.filter { it.who == fighter.who }
            val x = i * room + 10f
            val w = room - if (players == 1) 20f else 15f
            when (names[page]) {
                "Moves" -> moves(fighter, mine, x, from, w, height)
                "Specials" -> {
                    frame(x, from, w, height)
                    specials(fighter, mine, x + AIR, from + TOP_AIR, w - 2 * AIR, height - 2 * TOP_AIR)
                }
                "Finishers" -> {
                    frame(x, from, w, height)
                    finishers(fighter, mine, x + AIR, from + TOP_AIR, w - 2 * AIR, height - 2 * TOP_AIR)
                }
                else -> {
                    val size = min(620f, height - 100f)
                    val left = if (players == 1) 10f + (620f - size) / 2 else 640f - size / 2
                    if (i == 0) {
                        map(v, left, from, size)
                        val row = min((height - size - 16f) / 2, 60f)
                        val below = from + size + (height - size) / 2 - row
                        fun line(number: Int, name: String, value: String) {
                            val top = below + number * row + row * .08f
                            text(SMALL, name, left + 12f, top, min(row * .84f, 44f), PALE)
                            text(SMALL, value, left + size - 12f, top, min(row * .84f, 44f), INK, RIGHT)
                        }
                        line(0, "SECRETS", "${panel.secrets} / ${panel.secretsCap}")
                        line(1, "BEST COMBO", fighters.joinToString(" / ") { "${it.bestCombo}" })
                    }
                    if (players == 1) {
                        frame(650f, from, 620f, height)
                        val row = min((height - 2 * TOP_AIR) / (TITLE + ALL_FATALITIES), 62f)
                        fatalities(fighter, mine, 650f + AIR, from + TOP_AIR, 620f - 2 * AIR, row)
                    }
                }
            }
        }
    }

    /**
     * The game's own gauges, [k] times as large, for the second player from right to left. His health is in both when there
     * are two, for they share it. The game has no numbers for these and so there are none here.
     */
    private fun Pen.gauges(v: GamePanelFrame, fighter: MonksFighter, x: Float, y: Float, k: Float, mirrored: Boolean) {
        val panel = ShaolinMonksFrame(v)
        val most = panel.capacity
        // The bar is longer the more he can have, as in the game.
        val room = (90f + most * .24f).coerceAtMost(240f)
        val low = panel.health * 4 <= most
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(if (mirrored) -k else k, k)
        box(58f, 22f, 28f + room, 16f, Pen.BLACK, 0f)
        box(58f, 39f, 28f + room * .5f, 11f, Pen.BLACK, 0f)
        box(58f, 23f, 28f + room, 14f, DARK_RED, 0f)
        glow(58f, 23f, (28f + room) * panel.health / most, 14f, if (low) RED else GREEN)
        glow(58f, 40f, (28f + room * .5f) * fighter.energy / 100, 9f, BLUE)
        if (picture("orb", 0f, 0f, 86f, 69f)) {
            picture("rail", 86f, 18f, room, 6f)
            picture("rail", 86f, 35f, room, 6f)
            picture("rail", 86f, 47f, room * .5f, 6f)
            picture("tip", 86f + room, 8f, 31f, 44f)
            picture("end", 86f + room * .5f, 34.6f, 23f, 25.2f)
        } else {
            disc(37f, 34.5f, 27f, BRASS)
            disc(37f, 34.5f, 22f, 0xff4c4c4c.toInt())
            for (rail in floatArrayOf(20f, 37f)) line(62f, rail, 88f + room, rail, BRASS, 3f)
            line(60f, 49f, 86f + room * .5f, 49f, BRASS, 3f)
        }
        blood(fighter)
        canvas.restore()
        if (!mirrored && panel.members < 2) {
            text(BIG, fighter.name, x + 72f * k, y + 22.5f * k, 15f * k, YELLOW)
        } else {
            // There is no room for it on the smaller bar.
            val at = if (mirrored) x - 66f * k else x + 66f * k
            val align = if (mirrored) RIGHT else LEFT
            val used = text(BIG, fighter.name, at, y + 58f * k, 36f, YELLOW, align, 260f) + 24f
            text(SMALL, "${fighter.experience}", if (mirrored) at - used else at + used, y + 58f * k, 36f, INK, align, 170f)
        }
    }

    /** What the player has for fatalities: each part fills the orb, and a small one beside it for each that is full. */
    private fun Pen.blood(fighter: MonksFighter) {
        val full = fighter.rage / MonksFighter.FULL_PART
        val part = if (full >= fighter.parts && full > 0) 1f else fighter.rage % MonksFighter.FULL_PART / MonksFighter.FULL_PART.toFloat()
        if (fighter.parts > 0) {
            // It has a piece of the large one in it.
            val (dx, dy, w, h) = RING_PLACES[fighter.parts - 1]
            if (!picture("ring${fighter.parts}", 37f + dx, 34.5f + dy, w, h)) {
                for (i in 0 until fighter.parts) disc(37f + RINGS[i][0], 34.5f + RINGS[i][1], 7f, BRASS)
            }
            for (i in 0 until fighter.parts) disc(37f + RINGS[i][0], 34.5f + RINGS[i][1], 4f, if (i < full) RED else 0xffb8b8b8.toInt())
        }
        if (part > 0) {
            val level = 34.5f + 21f - 42f * part
            canvas.save()
            path.rewind()
            path.moveTo(12f, level)
            path.lineTo(62f, level)
            path.lineTo(62f, 60f)
            path.lineTo(12f, 60f)
            path.close()
            canvas.clipPath(path)
            disc(37f, 34.5f, 21f, if (full > 0) BLOOD else DARK_RED)
            canvas.restore()
        }
        picture("glass", 14f, 11f, 47f, 48f)
    }

    /** A bar that is lighter in its middle, as the game's are. */
    private fun Pen.glow(x: Float, y: Float, w: Float, h: Float, color: Int) {
        if (w <= 0) return
        box(x, y, w, h, color, 0f)
        box(x, y + h * .2f, w, h * .25f, 0x40ffffff, 0f)
        box(x, y + h * .7f, w, h * .3f, 0x50000000, 0f)
    }

    /** A dark field in the frame of the game's menu. */
    private fun Pen.frame(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, FIELD, 0f)
        val s = 2f // the size of the pixels of the frame, whose pictures have its shadow too
        if ("corner" !in pictures) {
            stroke(BRASS, 4f)
            canvas.drawRoundRect(x, y, x + w, y + h, 3f, 3f, paint)
            return
        }
        for (half in 0..1) {
            canvas.save()
            if (half == 1) canvas.scale(-1f, -1f, x + w / 2, y + h / 2)
            picture("over", x + 19 * s, y, w - 38 * s, 20 * s)
            picture("side", x, y + 20 * s, 20 * s, h - 40 * s)
            picture("corner", x - 3 * s, y - 3 * s, 22 * s, 23 * s)
            canvas.scale(-1f, 1f, x + w / 2, y)
            picture("corner", x - 3 * s, y - 3 * s, 22 * s, 23 * s)
            canvas.restore()
        }
    }

    /** The special moves in four groups by button, and the combos below them. */
    private fun Pen.moves(fighter: MonksFighter, mine: List<MonksMove>, x: Float, y: Float, w: Float, h: Float) {
        frame(x, y, w, h)
        val left = x + AIR
        val column = (w - 2 * AIR - GAP) / 2
        val room = h - 2 * TOP_AIR
        // First as large as there is use for, then the rest between the groups.
        val row = min(room / (2 * (LEVELS + TITLE) + COMBO_ROWS + .7f), 50f)
        val space = (room - (2 * (LEVELS + TITLE) + COMBO_ROWS) * row) / 2
        for (button in 0 until 4) {
            val at = left + button % 2 * (column + GAP)
            val top = y + TOP_AIR + button / 2 * ((LEVELS + TITLE) * row + space)
            val signs = signs(button, at, top, row)
            line(at + signs + 14f, top + row * .55f, at + column, top + row * .55f, RULE, 2f)
            val group = mine.filter { it.kind == MonksMove.SPECIAL && it.button == button }
            if (group.isEmpty()) text(SMALL, "LEVEL ${fighter.level(button)}", at, top + row * 2, row, YELLOW)
            for (move in group) move(fighter, move, at, top + (TITLE + move.number) * row, column, row)
        }
        val top = y + h - TOP_AIR - COMBO_ROWS * row
        line(left, top - space / 2, left + 2 * column + GAP, top - space / 2, RULE, 2f)
        text(BIG, "Combos", left, top, row * .96f, YELLOW)
        val combos = mine.filter { it.kind == MonksMove.COMBO }
        if (combos.isEmpty()) text(SMALL, bought(fighter), left, top + row * 1.2f, row, INK)
        // The title has the first place.
        for (combo in combos) {
            val place = combo.number + 1
            move(fighter, combo, left + place % 2 * (column + GAP), top + place / 2 * row, column, row)
        }
    }

    /** The game's signs for R1 and the button of a group. Returns how wide they are. */
    private fun Pen.signs(button: Int, x: Float, y: Float, size: Float): Float {
        var at = x + text(BIG, "\$", x, y, size, INK) + 8f
        at += text(SMALL, "+", at, y + size * .12f, size * .74f, INK) + 8f
        return at + text(BIG, BUTTONS[button].toString(), at, y, size, INK) - x
    }

    private fun bought(fighter: MonksFighter) = (0 until LEVELS).filter(fighter::hasCombo).joinToString("   ") { "${it + 1}" }

    /** The special moves of one of two players, below each other, with the button before the first of each group. */
    private fun Pen.specials(fighter: MonksFighter, mine: List<MonksMove>, x: Float, y: Float, w: Float, h: Float) {
        val row = min(h / (17f + 3 * .3f), 50f)
        var top = y
        for (button in 0 until 4) {
            val group = mine.filter { it.kind == MonksMove.SPECIAL && it.button == button }
            text(SMALL, "\$${BUTTONS[button]}", x, top + row * .08f, row * .9f, INK)
            if (group.isEmpty()) text(SMALL, "LEVEL ${fighter.level(button)}", x + 100f, top, row, YELLOW)
            for (move in group) move(fighter, move, x + 88f, top + move.number * row, w - 88f, row)
            top += (group.size.coerceAtLeast(1) + .3f) * row
        }
    }

    /** The combos and the fatalities of one of two players. */
    private fun Pen.finishers(fighter: MonksFighter, mine: List<MonksMove>, x: Float, y: Float, w: Float, h: Float) {
        val listed = min(mine.count { it.kind == MonksMove.FATALITY && fighter.found(it.number) } + 1, ALL_FATALITIES)
        val row = min(h / (LEVELS + listed + 2 * TITLE + .3f), 48f)
        text(BIG, "Combos", x, y, row, YELLOW)
        val combos = mine.filter { it.kind == MonksMove.COMBO }
        if (combos.isEmpty()) text(SMALL, bought(fighter), x, y + row * TITLE, row, INK)
        for (combo in combos) move(fighter, combo, x, y + (TITLE + combo.number) * row, w, row)
        fatalities(fighter, mine, x, y + (TITLE + LEVELS + .3f) * row, w, row)
    }

    /**
     * One special move or combo, in a [row] of its own: how to do it, or what it costs. Like the game's menu it names one that
     * he does not have only when he can pay for it. Of a special move after the next one the menu tells nothing, and so it is
     * not here.
     */
    private fun Pen.move(fighter: MonksFighter, move: MonksMove, x: Float, y: Float, w: Float, row: Float) {
        val sale = sale(fighter, move)
        if (sale == Sale.Later) return
        val name = if (sale == Sale.Has || sale == Sale.CanBuy) move.name.uppercase() else "???"
        val end = if (sale == Sale.Has) signs(move) else "${move.cost}"
        var size = min(row * .92f, 40f)
        val locked = sale != Sale.Has
        val natural = (pictures.width(SMALL, name) + pictures.width(SMALL, end)) * size / SMALL.height + (if (locked) size else 0f) + 16f
        if (natural > w) size *= w / natural
        val top = y + (row - size) / 2
        val used = if (end.isEmpty()) 0f else text(SMALL, end, x + w, top, size, when (sale) {
            Sale.Has -> PALE
            Sale.CanBuy -> PURCHASE
            else -> LOCK
        }, RIGHT, w * .6f)
        text(SMALL, name, x, top, size, when (sale) {
            Sale.Has -> INK
            Sale.CanBuy -> PURCHASE
            else -> GREY
        }, width = w - used - (if (locked) size else 0f) - 14f)
        if (!locked) return
        val left = x + w - used - size * .95f
        if (!picture("lock", left, top, size * .74f, size * .86f, if (sale == Sale.CanBuy) YELLOW else LOCK))
            box(left, top + size * .3f, size * .6f, size * .5f, LOCK, 2f)
    }

    internal enum class Sale { Has, CanBuy, TooDear, Later }

    /** The special moves of a button are for sale one after the other. */
    internal fun sale(fighter: MonksFighter, move: MonksMove): Sale {
        val special = move.kind == MonksMove.SPECIAL
        val level = if (special) fighter.level(move.button) else 0
        return when {
            if (special) move.number < level else fighter.hasCombo(move.number) -> Sale.Has
            special && move.number > level -> Sale.Later
            fighter.experience >= move.cost -> Sale.CanBuy
            else -> Sale.TooDear
        }
    }

    /** The signs of a move without what they say twice: for a special move those of its group. */
    private fun signs(move: MonksMove): String {
        val text = if (move.kind == MonksMove.SPECIAL) move.buttons.replace("\$ + ${BUTTONS[move.button]}", "").substringBefore(". ") else move.buttons
        // Between two signs a comma says nothing.
        return text.trim(' ', ',', '.').replace(HOLD, "HOLD $1S ").replace(PRESS, "").replace(COMMA, "").replace(SPACES, " ").replace(" / ", "/").replace(" + ", "+").uppercase().trim()
    }

    /** Only those he has found. The game's own list has question marks for the others, and here one row stands for them all. */
    private fun Pen.fatalities(fighter: MonksFighter, all: List<MonksMove>, x: Float, y: Float, w: Float, row: Float) {
        val mine = all.filter { it.kind == MonksMove.FATALITY }
        val found = mine.filter { fighter.found(it.number) }
        text(BIG, "Fatalities", x, y, min(row, 50f), YELLOW)
        if (mine.isNotEmpty()) text(SMALL, "${found.size} / ${mine.size}", x + w, y + row * .06f, min(row * .86f, 44f), INK, RIGHT)
        val ready = fighter.rage >= MonksFighter.FULL_PART
        val size = min(row * .92f, 44f)
        for ((i, move) in found.withIndex()) {
            val top = y + (TITLE + i) * row
            // The game writes them far apart.
            val signs = text(SMALL, move.buttons.replace(" ", ""), x + w, top, size, PALE, RIGHT, w / 2)
            text(SMALL, move.name.uppercase(), x, top, size, if (ready) INK else PALE, width = w - signs - 20f)
        }
        if (found.size < mine.size) text(SMALL, "???", x, y + (TITLE + found.size) * row, size, GREY)
    }

    /** The map of the room that the game has for its own screen, with the places it marks there. It does not turn here. */
    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, size: Float) {
        val panel = ShaolinMonksFrame(v)
        frame(x, y, size, size)
        val there = panel.room != 0 && picture(ROOM, x, y, size, size)
        val k = size / ROOM_SIZE
        val middleX = x + size / 2
        val middleY = y + size / 2
        // The reading can be a room ahead of the picture.
        if (!there || panel.room != panel.scene) return
        for (i in 0 until panel.nearby) {
            val mark = MonksMark(v, i)
            val side = 13f * k
            val markX = (middleX + mark.east * k - side / 2).coerceIn(x + 6f, x + size - side - 6f)
            val markY = (middleY - mark.north * k - side / 2).coerceIn(y + 6f, y + size - side - 6f)
            if (!picture("mark${mark.kind}", markX, markY, side, side)) disc(markX + side / 2, markY + side / 2, side / 3, BLUE)
        }
        for (i in panel.members - 1 downTo 0) {
            val fighter = MonksFighter(v, i)
            if (!fighter.onMap) continue
            canvas.save()
            canvas.translate(middleX + fighter.east * k, middleY - fighter.north * k)
            canvas.rotate(fighter.facing.toFloat(), 0f, 0f)
            val side = 11f * k
            if (!picture("arrow${i + 1}", -side / 2, -side / 2, side, side)) {
                path.rewind()
                path.moveTo(0f, -side / 2)
                path.lineTo(side * .4f, side / 2)
                path.lineTo(-side * .4f, side / 2)
                path.close()
                fill(ARROWS[i])
                canvas.drawPath(path, paint)
            }
            canvas.restore()
        }
    }

    /**
     * Text in one of the game's two fonts, whose top is at [y]. The signs in it keep their colours. Returns how wide it is.
     */
    private fun Pen.text(
        sheet: Sheet, text: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = LEFT,
        width: Float = Float.MAX_VALUE,
    ): Float {
        val natural = pictures.width(sheet, text) * size / sheet.height
        if (natural <= 0 || text.any { it != ' ' && it !in sheet.characters }) {
            val plain = buildString { for (ch in text) append(PLAIN[ch] ?: ch) }
            label(plain, x, y + size * .82f, size * .88f, color, align, bold = true, width = width)
            return min(width, paint.measureText(plain))
        }
        val shrink = min(1f, width / natural)
        val cell = size / sheet.height * sheet.width * shrink
        val height = size * shrink
        var at = when (align) {
            RIGHT -> x - natural * shrink
            CENTER -> x - natural * shrink / 2
            else -> x
        }
        // Signs and letters by turns.
        var from = 0
        while (from < text.length) {
            val signs = text[from] in PLAIN
            var until = from
            while (until < text.length && (text[until] in PLAIN) == signs) until++
            val part = text.substring(from, until)
            pictures.text(canvas, sheet, part, at, y + (size - height) / 2, cell, height, if (signs) 0 else color)
            at += (pictures.width(sheet, part) + sheet.gap) * cell / sheet.width
            from = until
        }
        return natural * shrink
    }

    companion object {
        /** After this time without their names the page does without the moves. */
        const val WAIT_MS = 4000L
        private const val ROOM = "room"
        private const val MOVES = "moves"

        /** Less than this of a letter's edge does not count. */
        private const val FAINT = 32

        /** The room's map is the first of the game's pictures in memory. */
        private const val ROOM_PART = GamePanelNative.DISC_PART shl 1
        private const val ROOM_SIZE = 128f

        /** The pages for one player and for two, in the order in which they turn. */
        private val PAGES = arrayOf(arrayOf("Moves", "Map"), arrayOf("Specials", "Finishers", "Map"))
        private const val HEADER = 154f

        /** From a frame's edge to what is in it, at the sides and above, and between two columns. */
        private const val AIR = 28f
        private const val TOP_AIR = 22f
        private const val GAP = 44f

        /** How many moves a button has at most, and how many combos and fatalities there are. */
        private const val LEVELS = 5
        private const val COMBO_ROWS = 3
        private const val ALL_FATALITIES = 11

        /** The height of a title in rows. */
        private const val TITLE = 1.3f

        /** The buttons of the kinds of special moves, as the game writes them in its texts. */
        private const val BUTTONS = "*~|^"

        private val GROUND = 0xff0d1013.toInt()
        private val FIELD = 0xff1b2329.toInt()
        private val BRASS = 0xff9c8055.toInt()
        private val YELLOW = 0xfff6ea3c.toInt()
        private val PALE = 0xffe0dccb.toInt()
        private val GREY = 0xff78828a.toInt()
        private val PURCHASE = 0xff3fce4a.toInt()
        private val RULE = 0xff4a4438.toInt()
        private val LOCK = 0xffc8201c.toInt()
        private val RED = 0xffe8201c.toInt()
        private val BLOOD = 0xffb42626.toInt()
        private val DARK_RED = 0xff7c0c0c.toInt()
        private val GREEN = 0xff12901c.toInt()
        private val BLUE = 0xff2438c8.toInt()
        private val ARROWS = intArrayOf(0xffff3a30.toInt(), 0xff50a0ff.toInt())

        /** The small orbs around the large one, the first to fill first, and the pictures with one, two and three of their rings. */
        private val RINGS = arrayOf(floatArrayOf(-15f, 30f), floatArrayOf(-28f, 17f), floatArrayOf(-32f, 0f))
        private val RING_PLACES = arrayOf(floatArrayOf(-25f, 17f, 25f, 22f), floatArrayOf(-37f, 3f, 37f, 36f), floatArrayOf(-41f, -14f, 41f, 53f))

        private val LEFT = Paint.Align.LEFT
        private val HOLD = Regex("\\(Hold (\\d) sec\\.?\\)")
        private val PRESS = Regex("[Pp]ress ")
        private val COMMA = Regex(" *, *")
        private val SPACES = Regex(" {2,}")

        /** What stands for the signs without the game's font. */
        private val PLAIN = mapOf(
            '*' to "□", '~' to "△", '|' to "○", '=' to "✕", '@' to "L1", '#' to "L2", '$' to "R1", '^' to "R2", '{' to "↑", '}' to "↓",
            '<' to "←", '>' to "→", ']' to "L", '`' to "R",
        )

        private val WHOLE = arrayOf(ROOM, MOVES, "letters", "small")
        private val CUTS = mapOf(
            "orb" to Cut("gauges", 0, 0, 86, 69),
            "rail" to Cut("gauges", 87, 0, 6, 6),
            "tip" to Cut("gauges", 86, 24, 32, 45),
            "end" to Cut("gauges", 94, 0, 24, 21),
            "glass" to Cut("gauges", 118, 0, 47, 48),
            "ring1" to Cut("gauges", 209, 48, 25, 22),
            "ring2" to Cut("gauges", 171, 48, 37, 36),
            "ring3" to Cut("gauges", 129, 48, 41, 53),
            "lock" to Cut("gauges", 223, 101, 14, 16),
            "mark0" to Cut("gauges", 128, 102, 32, 32),
            "mark1" to Cut("gauges", 160, 102, 32, 32),
            "mark2" to Cut("gauges", 160, 166, 32, 32),
            "mark3" to Cut("gauges", 128, 134, 32, 32),
            "arrow1" to Cut("gauges", 160, 198, 32, 31, ARROWS[0]),
            "arrow2" to Cut("gauges", 160, 198, 32, 31, ARROWS[1]),
            "corner" to Cut("frames", 84, 60, 22, 23),
            "over" to Cut("frames", 72, 59, 10, 20),
            "side" to Cut("frames", 107, 59, 20, 11),
        )

        // The numbers of the letters in the game's fonts go row by row. The ones with accents are not used.
        private const val CAPITALS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        private fun none(count: Int) = "\u0001".repeat(count)
        private val BIG = Sheet(
            "letters", CAPITALS + CAPITALS.lowercase() + "0123456789-+®/.,;:?%!&\"'" + none(49) + "()[@#\$^]`" + none(1) + "><{}*~=|\\",
            12, 21, 21, shaped = true, gap = 1, space = 7,
        )
        private val SMALL = Sheet(
            "small", CAPITALS + "0123456789-+" + none(1) + "/.,;:?%!\"'" + none(10) + "&" + none(15) + "()[@#\$^<>{}*~=|",
            10, 12, 14, shaped = true, gap = 1, space = 5,
        )
    }
}
