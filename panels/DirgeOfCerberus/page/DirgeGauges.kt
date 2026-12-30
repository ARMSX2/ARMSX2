// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/**
 * Dirge of Cerberus: the map with what there is to do, which the game has only in a menu, with the gauges, the gun in hand with
 * its parts and the bag around it. The pictures and the lettering are those of the game's own display and menus.
 */
internal class DirgeGauges : GameGauges() {
    /** A part of one of the game's pictures. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int)

    /** The map belongs to the scene, and the goal to the step of the story in it. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val changing: Int get() = GOAL_PART
    override fun painted(v: GamePanelFrame): Int = if (v[Field.Scene] > 0) v[Field.Scene] shl 8 or (v[Field.StoryStep] and 0xff) else 0
    override fun stays(name: String): Boolean = name != "map" && name != "goal"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for (name in listOf("map", "goal", "items", "tasks")) textures[name]?.let { put(name, it) }
        for ((name, cut) in CUTS) textures[cut.from]?.let { put(name, Bitmap.createBitmap(it, cut.x, cut.y, cut.w, cut.h)) }
        // Its light is on black, which is only added to what is there in the game.
        this["glow"]?.let { put("glow", light(it)) }
        this["orb"]?.let { orb -> MATERIA.forEachIndexed { i, materia -> put("orb${i + 1}", dyed(orb, materia.orb)) } }
        for ((_, state) in AILMENTS) this[state]?.let { put(state, dyed(it, 0xc88888)) }
        for ((i, mark) in MARK_PICTURES.withIndex()) this[mark]?.let { put("mark$i", dyed(it, MARK_COLOURS[i])) }
        val letters = textures["letters"]
        val more = textures["more"]
        if (letters != null && more != null) {
            put(PLAIN.name, sheet(PLAIN, listOf(more to 208, letters to 208, more to 224), letters))
            put(WIDE.name, sheet(WIDE, listOf(letters to 128, more to 144, letters to 144), null))
        }
    }

    private fun light(from: Bitmap): Bitmap {
        val pixels = IntArray(from.width * from.height)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, from.height)
        for (i in pixels.indices) pixels[i] = (pixels[i] and 0xff) shl 24 or 0xffffff
        return Bitmap.createBitmap(pixels, from.width, from.height, Bitmap.Config.ARGB_8888)
    }

    /** The picture's own colours multiplied with another one, as the game does it: 0x80 leaves them as they are. */
    private fun dyed(from: Bitmap, color: Int): Bitmap {
        val pixels = IntArray(from.width * from.height)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, from.height)
        for (i in pixels.indices) {
            var p = pixels[i] and (0xff shl 24)
            for (bit in intArrayOf(16, 8, 0)) p = p or (min(255, (pixels[i] ushr bit and 0xff) * (color ushr bit and 0xff) / 0x80) shl bit)
            pixels[i] = p
        }
        return Bitmap.createBitmap(pixels, from.width, from.height, Bitmap.Config.ARGB_8888)
    }

    /** The game has the rows of its lettering in turns in two pictures. The [signs] go to the first cells, which it does not need. */
    private fun sheet(sheet: Sheet, rows: List<Pair<Bitmap, Int>>, signs: Bitmap?): Bitmap {
        val image = blank(LETTERS, rows.size * sheet.height)
        val pixels = IntArray(LETTERS * sheet.height)
        for ((i, row) in rows.withIndex()) {
            row.first.getPixels(pixels, 0, LETTERS, 0, row.second, LETTERS, sheet.height)
            image.setPixels(pixels, 0, LETTERS, 0, i * sheet.height, LETTERS, sheet.height)
        }
        for ((i, place) in SIGNS.withIndex()) {
            signs?.getPixels(pixels, 0, LETTERS, place.first * sheet.width, place.second, sheet.width, sheet.height)
            if (signs != null) image.setPixels(pixels, 0, LETTERS, i * sheet.width, 0, sheet.width, sheet.height)
        }
        return image
    }

    override val bar = BarColours(0xff1a0a0a.toInt(), PALE, ROSE)

    /** Whether the map shows all of the area instead of what is around him. */
    private var whole = false

    /** Whether the bag has the room of the map and the gun. */
    private var open = false

    private var from: FloatArray? = null
    private var rows = emptyList<ItemRow>()
    private var tasksFrom: FloatArray? = null
    private var tasks = emptyList<String>()
    private var goalFrom: FloatArray? = null
    private var goal = listOf("", "")

    /** A row of the picture "items". */
    private class ItemRow(val kind: Int, val name: String)

    private fun text(from: FloatArray, at: Int, size: Int): String =
        String(CharArray(size * 4) { (from[at + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    private fun read(pictures: Pictures) {
        val items = pictures.numbers("items")
        if (items !== from) {
            from = items
            rows = List((items?.size ?: 0) / 8) { ItemRow(items!![it * 8].toRawBits(), text(items, it * 8 + 1, 7)) }
        }
        val names = pictures.numbers("tasks")
        if (names !== tasksFrom) {
            tasksFrom = names
            tasks = List((names?.size ?: 0) / 8) { text(names!!, it * 8, 8) }
        }
        val texts = pictures.numbers("goal")
        if (texts !== goalFrom) {
            goalFrom = texts
            goal = List(2) { if (texts != null && texts.size >= 48) text(texts, it * 24, 24).trim() else "" }
        }
    }

    private fun item(number: Int): ItemRow? = rows.getOrNull(number - 1)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Weapon, Item.Ammunition)

    override fun Pen.ground() {
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(0f, top - 80f, 0f, bottom, 0xff0d0606.toInt(), 0xff3c1512.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, top - 80f, right, bottom, paint)
        paint.shader = null
        var y = top - 80f
        while (y < bottom) {
            box(left, y, right - left, 2f, 0x26000000, 0f)
            y += 5f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val head = grow(158f, 190f)
        gauges(v, top + grow(0f, 8f), head)
        if (v[Field.Selected] < 0) {
            // There is no gun and no bag, and the game's menu has only the map.
            val goalTop = bottom - grow(60f, 72f)
            goal(v, goalTop, bottom - 4f - goalTop)
            if (v[Field.Scene] > 0) map(v, EDGE, top + head, WIDTH - 2 * EDGE, goalTop - 8f - top - head)
            return
        }
        record(v, RECORD, top + grow(6f, 14f), head - 14f)

        val goalTop = bottom - grow(60f, 72f)
        // With one task there is a row for all that is counted. More have a row of their own, and four of them two rows.
        val perRow = when (val count = v[Field.Tasks]) {
            0, 1 -> listOf(3 + count)
            2, 3 -> listOf(3, count)
            else -> listOf(3, 2, count - 2)
        }
        val countHeight = grow(48f, 60f)
        val countTop = goalTop - countHeight * perRow.size
        val from = top + head
        goal(v, goalTop, bottom - 4f - goalTop)
        counters(v, countTop, countHeight, perRow)
        val height = countTop - 8f - from
        if (open && v[Field.Scene] > 0) {
            bag(v, EDGE, from, WIDTH - 2 * EDGE, height)
            return
        }
        val side = WIDTH - EDGE - SPLIT - 18f
        if (v[Field.Scene] == 0) {
            // Where there is no map the bag has its room.
            bag(v, EDGE, from, SPLIT - EDGE, height)
            gun(v, SPLIT + 18f, from, side, height)
            return
        }
        map(v, EDGE, from, SPLIT - EDGE, height)
        val gunHeight = grow(318f, 430f)
        gun(v, SPLIT + 18f, from, side, gunHeight)
        bag(v, SPLIT + 18f, from + gunHeight + 10f, side, height - gunHeight - 10f)
    }

    // ---- The lettering ----

    /** Writes in the game's plain letters, or with [wide] in those of its numbers. [y] is the middle of the line. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = PALE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        wide: Boolean = false,
    ): Float {
        val sheet = if (wide) WIDE else PLAIN
        // A cell is as high as 16 of its pixels, of which the capitals have 11.
        val scale = h / 11f
        val natural = pictures.width(sheet, text) * scale * STRETCH
        if (natural > 0) {
            val k = min(1f, room / natural)
            val w = natural * k
            val at = when (align) {
                RIGHT -> x - w
                CENTER -> x - w / 2
                else -> x
            }
            if (pictures.text(canvas, sheet, text, at, y - 8f * scale, sheet.width * scale * STRETCH * k, 16f * scale, color)) return w
        }
        label(text.filter { it >= ' ' }, x, y + h * .5f, h * 1.36f, color, align, bold = wide, width = room)
        return min(room, paint.measureText(text))
    }

    /** The silver edge of the game's windows, thicker in the middle. */
    private fun Pen.edge(x: Float, y: Float, w: Float, down: Boolean = true) {
        val d = if (down) 1f else -1f
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + 3f * d)
        path.lineTo(x + w * .78f, y + 3f * d)
        path.lineTo(x + w * .78f - 14f, y + 9f * d)
        path.lineTo(x + w * .22f + 14f, y + 9f * d)
        path.lineTo(x + w * .22f, y + 3f * d)
        path.lineTo(x, y + 3f * d)
        path.close()
        fill(SILVER)
        canvas.drawPath(path, paint)
    }

    /** The plate with a pointed end that the game has the name of a menu on. */
    private fun Pen.plate(text: String, x: Float, y: Float, w: Float, h: Float) {
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w - h / 2, y)
        path.lineTo(x + w, y + h / 2)
        path.lineTo(x + w - h / 2, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(CRIMSON)
        canvas.drawPath(path, paint)
        stroke(0xff9a5a58.toInt(), 2f)
        canvas.drawPath(path, paint)
        write(text, x + 18f, y + h / 2, h * .52f, 0xfff0bcb8.toInt(), wide = true)
    }

    // ---- The gauges ----

    private fun Pen.slanted(x: Float, y: Float, w: Float, h: Float, lean: Float, color: Int, dark: Int) {
        if (w <= 0f) return
        path.rewind()
        path.moveTo(x + lean, y)
        path.lineTo(x + w + lean, y)
        path.lineTo(x + w, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        paint.shader = LinearGradient(0f, y, 0f, y + h, color, dark, Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        paint.shader = null
    }

    /** The game's own gauges, whose places are given here as on its screen of 512 by 448. */
    private fun Pen.gauges(v: GamePanelFrame, from: Float, head: Float) {
        val ky = head / 45f
        val kx = 3.98f
        fun x(at: Float) = EDGE - 6f + (at - 17f) * kx
        fun y(at: Float) = from + (at - 14f) * ky
        fun part(name: String, px: Float, py: Float, w: Float, h: Float, color: Int = 0) = picture(name, x(px), y(py), w * kx, h * ky, color)

        // The materia of the gun gives the blade's jewel its colour.
        val materia = MATERIA.getOrNull(v[Field.Materia] - 1)
        val low = v[Field.Health] < v[Field.Capacity] / 4
        box(x(69f), y(24f), 159f * kx, 4f * ky, 0x99000000.toInt(), 0f)
        box(x(66f), y(30f), 128f * kx, 6f * ky, 0x99000000.toInt(), 0f)
        slanted(x(66f), y(29.6f), 124f * kx * v[Field.Health] / v[Field.Capacity].coerceAtLeast(1), 6.4f * ky, 4f * kx,
            if (low) 0xffff5046.toInt() else 0xffe79a9c.toInt(), if (low) 0xffa01818.toInt() else 0xffa8565c.toInt())
        slanted(x(103f), y(23.8f), 124f * kx * v[Field.Magic] / v[Field.MagicCap].coerceAtLeast(1), 4.4f * ky, 3f * kx, 0xff9fb2ea.toInt(), 0xff5566a4.toInt())
        if (materia != null) {
            part("glow", 9f, 2f, 66f, 66f, materia.outer or OPAQUE)
            part("glow", 17f, 10f, 50f, 50f, materia.inner or OPAQUE)
        }
        val drawn = part("blade", 17f, 17f, 177f, 23f)
        part("emblem", 17f, 40f, 70f, 14f)
        part("tip", 194f, 22f, 56f, 14f)
        if (!drawn) {
            line(x(103f), y(22f), x(232f), y(22f), SILVER, 4f)
            line(x(60f), y(37f), x(192f), y(37f), SILVER, 4f)
            disc(x(41f), y(37f), 13f * ky, STEEL)
            disc(x(41f), y(37f), 9f * ky, Pen.BLACK)
        }
        if (materia != null) {
            if (!part("orb${v[Field.Materia]}", 32f, 28f, 18f, 18f)) disc(x(41f), y(37f), 8f * ky, materia.outer or OPAQUE)
            part("pinleft", 30f, 40f, 8f, 8f)
            part("pinright", 46f, 40f, 8f, 8f)
            part("pintop", 40f, 24f, 2f, 8f)
            write("Lv.${v[Field.MateriaLevel]}", x(80f), y(23.6f), 6.8f * ky, INK_SOFT, CENTER, 34f * kx, wide = true)
        }
        if (!part("hp", 64f, 46f, 23f, 8f, if (low) 0xffff5046.toInt() else ROSE)) label("HP", x(64f), y(54f), 34f, ROSE, bold = true)
        // It is what counts most, so it is larger than in the game.
        val wide = write("${v[Field.Health]}/${v[Field.Capacity]}", x(94f), y(48.4f), 13f * ky, if (low) 0xffff7a6e.toInt() else Pen.INK, wide = true)
        // Beside it, up to the level.
        val states = AILMENTS.filter { v[Field.Ailments] ushr it.first and 1 != 0 }
        var at = x(94f) + wide + 20f
        val step = min(56f, (RECORD - 12f - at) / states.size.coerceAtLeast(1))
        for ((_, icon) in states) {
            val size = step * .86f
            if (!picture(icon, at, y(48.4f) - size / 2, size, size)) disc(at + size / 2, y(48.4f), size * .4f, GILT)
            at += step
        }
    }

    private fun Pen.record(v: GamePanelFrame, x: Float, y: Float, h: Float) {
        val w = WIDTH - EDGE - x
        val row = h / 4
        val rows = listOf(
            Triple("LEVEL", "${v[Field.Level]}", GOLDEN), Triple("EXP", "${v[Field.Experience]}", SKY),
            Triple("NEXT", "${v[Field.ExperienceCap]}", LEAF), Triple("GIL", "${v[Field.Money]}", PALE),
        )
        for ((i, line) in rows.withIndex()) {
            val middle = y + (i + .5f) * row
            write(line.first, x, middle, row * .56f, line.third, wide = true)
            write(line.second, x + w, middle, row * .66f, Pen.INK, RIGHT, w - 124f, wide = true)
            if (i > 0) line(x, middle - row / 2, x + w, middle - row / 2, 0x40e0b0a8, 1.5f)
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val title = grow(44f, 52f)
        plate("Map", x, y, 150f, title - 6f)
        box(x + 164f, y, w - 164f, title - 6f, Pen.BLACK, 0f)
        line(x + 164f, y, x + w, y, SILVER, 2f)
        line(x + 164f, y + title - 6f, x + w, y + title - 6f, SILVER, 2f)
        write(goal[0], x + 164f + (w - 164f) / 2, y + title / 2 - 3f, title * .54f, Pen.INK, CENTER, w - 190f)

        val from = y + title
        val high = h - title
        box(x, from, w, high, Pen.BLACK, 0f)
        if (!discToCome || "map" in pictures) sheet(v, x, from, w, high)
        edge(x, from, w)
        edge(x, from + high, w, down = false)
        onTap(x, y, w, h) { whole = !whole }
    }

    /** What the map's window shows: its left and upper edge in the picture, and units to a pixel. */
    private class Window(val left: Float, val top: Float, val k: Float)

    private fun Pen.sheet(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val px = SIDE / 2 + v[Field.East] / 16f
        val py = SIDE / 2 - v[Field.North] / 16f
        // The whole picture has the game's frame around it, and otherwise there is a part of it on two sides.
        val rim = if (whole) 0f else 1.5f
        val inX = x + BORDER_X * rim
        val inY = y + BORDER_Y * rim + 6f
        val inW = w - BORDER_X * rim
        val inH = h - BORDER_Y * rim - 12f
        val k = if (whole) min(inW, inH) / SIDE else maxOf(NEAR, inW / (SIDE - 2 * BORDER_X))
        fun edge(at: Float, room: Float, border: Float): Float {
            val seen = room / k
            val most = SIDE - border - seen
            return if (most <= border) (SIDE - seen) / 2 else (at - seen / 2).coerceIn(border, most)
        }
        val window = Window(edge(px, inW, BORDER_X), edge(py, inH, BORDER_Y), k)

        canvas.save()
        canvas.clipRect(inX, inY, inX + inW, inY + inH)
        if (!picture("map", inX - window.left * k, inY - window.top * k, SIDE * k, SIDE * k)) {
            // At least the squares of the game's grid.
            for (i in 0..16) {
                line(inX + (i * 32f - window.left) * k, inY, inX + (i * 32f - window.left) * k, inY + inH, 0x66b07a78, 2f)
                line(inX, inY + (i * 32f - window.top) * k, inX + inW, inY + (i * 32f - window.top) * k, 0x66b07a78, 2f)
            }
        }
        for (i in 0 until v[Field.Nearby].coerceIn(0, MARKS)) mark(v, i, window, inX, inY, inW, inH)
        player(v, inX + (px - window.left) * k, inY + (py - window.top) * k)
        canvas.restore()

        if (!whole) {
            // The rows and columns of the game's own frame stay at the edge, as on its page.
            canvas.save()
            canvas.clipRect(inX, y, inX + inW, inY)
            picture("map", inX - window.left * k, y + 6f, SIDE * k, SIDE * rim)
            canvas.restore()
            canvas.save()
            canvas.clipRect(x, inY, inX, inY + inH)
            picture("map", x, inY - window.top * k, SIDE * rim, SIDE * k)
            canvas.restore()
            box(x, y, inX - x, inY - y, 0xff2f1c1f.toInt(), 0f)
        }

        sign(x + w - 76f, y + h - 80f, 64f, plus = whole)
    }

    /** Says that a tap shows more of something, or less. */
    private fun Pen.sign(x: Float, y: Float, size: Float, plus: Boolean) {
        box(x, y, size, size, 0xd9301214.toInt(), 8f)
        stroke(ROSE, 3f)
        canvas.drawRoundRect(x, y, x + size, y + size, 8f, 8f, paint)
        line(x + size / 4, y + size / 2, x + size * 3 / 4, y + size / 2, PALE, 5f)
        if (plus) line(x + size / 2, y + size / 4, x + size / 2, y + size * 3 / 4, PALE, 5f)
    }

    /** A mark of the game's map. One that is not in the window waits at its edge. */
    private fun Pen.mark(v: GamePanelFrame, index: Int, window: Window, x: Float, y: Float, w: Float, h: Float) {
        val bits = v.values[Field.Points.ordinal + MARKS_AT + index]
        val kind = bits ushr 28
        val mx = x + (SIDE / 2 + (bits shl 4 shr 18) / 16f - window.left) * window.k
        val my = y + (SIDE / 2 - (bits shl 18 shr 18) / 16f - window.top) * window.k
        val cx = mx.coerceIn(x + 26f, x + w - 26f)
        val cy = my.coerceIn(y + 26f, y + h - 26f)
        val color = MARK_COLOURS[kind.coerceIn(MARK_COLOURS.indices)] or (0xff shl 24)
        if (cx != mx || cy != my) {
            canvas.save()
            canvas.rotate(Math.toDegrees(kotlin.math.atan2(mx - cx, cy - my).toDouble()).toFloat(), cx, cy)
            path.rewind()
            path.moveTo(cx, cy - 20f)
            path.lineTo(cx + 18f, cy + 14f)
            path.lineTo(cx - 18f, cy + 14f)
            path.close()
            fill(0xffffa040.toInt())
            canvas.drawPath(path, paint)
            canvas.restore()
            return
        }
        // The game has thin lines across the first two kinds.
        if (kind < 2) {
            line(cx - 60f, cy, cx + 60f, cy, color and 0x99ffffff.toInt(), 2f)
            line(cx, cy - 60f, cx, cy + 60f, color and 0x99ffffff.toInt(), 2f)
        }
        if (!picture("mark${kind.coerceIn(MARK_COLOURS.indices)}", cx - 21f, cy - 21f, 42f, 42f)) {
            stroke(color, 6f)
            canvas.drawCircle(cx, cy, 16f, paint)
        }
    }

    private fun Pen.player(v: GamePanelFrame, x: Float, y: Float) {
        canvas.save()
        canvas.rotate(v[Field.Facing].toFloat(), x, y)
        for ((size, color) in listOf(1.24f to 0xffffd0c8.toInt(), 1f to 0xfff23c3c.toInt())) {
            path.rewind()
            path.moveTo(x, y - 27f * size)
            path.lineTo(x + 19f * size, y + 17f * size)
            path.lineTo(x, y + 8f * size)
            path.lineTo(x - 19f * size, y + 17f * size)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    // ---- The gun and the bag ----

    /** One of the guns, as GamePanels::DIRGE_GUN_SIZE describes it. The one after his own three he has for a while only. */
    internal class Gun(v: GamePanelFrame, index: Int) {
        private val at = Field.Points.ordinal + index * GUN_SIZE
        private val values = v.values
        fun slot(number: Int): Int = values[at + number / 3] ushr number % 3 * 10 and 0x3ff
        val rounds = values[at + 2] shr 16
        val holds = values[at + 2].toShort().toInt()
        val left = values[at + 3] shr 16
        val frame = values[at + 3] and 7
        val barrel = values[at + 3] ushr 4 and 3

        /** What the game shows for it, which has two lines for each number that nobody counts. */
        val load: String get() = if (rounds < 0) "--/--" else "$rounds/$holds"
    }

    private fun Pen.gun(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val number = v[Field.Selected].coerceIn(0, GUNS)
        val gun = Gun(v, number)
        val upper = h * .44f
        box(x, y, w, h, 0x80000000.toInt(), 0f)
        // The numbers of the guns, with the one in hand lit.
        for (i in 0 until GUNS) {
            val nx = x + 14f + i * 48f
            val lit = i == number
            if (lit) box(nx - 6f, y + 12f, 44f, 44f, CRIMSON, 4f)
            if (!picture("number$i", nx, y + 14f, 32f, 40f, if (lit) Pen.INK else 0xff8a5a5c.toInt()))
                label("${i + 1}", nx + 16f, y + 47f, 40f, if (lit) Pen.INK else 0xff8a5a5c.toInt(), CENTER, bold = true)
        }
        silhouette(gun, x + 14f, y + 62f, w * .46f, upper - 72f)

        val end = x + w - 14f
        write(gun.load, end, y + upper * .3f, upper * .27f, if (gun.rounds == 0) 0xffff5046.toInt() else Pen.INK, RIGHT, w * .5f, wide = true)
        val middle = y + upper * .73f
        if (gun.left < 0) picture("endless", end - 70f, middle - 25f, 70f, 50f, PALE)
        else {
            val wide = write("${gun.left}", end, middle, upper * .2f, if (gun.left == 0) 0xffff5046.toInt() else PALE, RIGHT, w * .3f, wide = true)
            picture("bullet", end - wide - 52f, middle - 20f, 40f, 40f)
        }

        chain(v, x + 14f, y + upper + 9f, w - 28f)

        // The names begin a little below the line, and the two others beside them.
        val under = y + upper + 26f
        val others = (0 until GUNS).filter { it != number }
        if (number == GUNS) {
            // It has no parts, and his own three are in their place.
            val wide = (w - 28f) / GUNS
            for (i in others) other(v, i, x + 14f + i * wide, under, wide - 8f, min(y + h - 12f - under, 96f))
            return
        }
        val row = (y + h - 4f - under) / PARTS
        for (i in 0 until PARTS) {
            val part = item(gun.slot(i))
            val line = under + (i + .5f) * row
            icon(SLOT_ICONS[i], x + 14f, line, min(row, 40f), if (part == null) 0x66 else 0xff)
            if (part != null) write(part.name, x + 60f, line, min(row * .62f, 22f), Pen.INK, room = w - 72f - OTHERS)
            else line(x + 62f, line, x + 106f, line, 0x66b07a78, 3f)
        }

        val high = (y + h - under) / others.size
        for ((n, i) in others.withIndex()) other(v, i, x + w - OTHERS + 6f, under + n * high, OTHERS - 16f, high - 8f)
    }

    /** One of his guns that is not in hand, with what is in it. */
    private fun Pen.other(v: GamePanelFrame, index: Int, x: Float, y: Float, w: Float, h: Float) {
        val gun = Gun(v, index)
        box(x, y, w, h, 0x66401818, 4f)
        if (!picture("number$index", x + 8f, y + 8f, 22f, 28f, FAINT)) label("${index + 1}", x + 19f, y + 34f, 32f, FAINT, CENTER, bold = true)
        val high = min(h + 8f, 110f)
        silhouette(gun, x + 40f, y + 6f, w - 50f, high * .40f, 0xff9a5a5c.toInt())
        write(gun.load, x + w - 10f, y + high * .68f, 23.5f, PALE, RIGHT, w - 20f, wide = true)
    }

    /** The gun's own form on the game's display, of a barrel and a frame. */
    private fun Pen.silhouette(gun: Gun, x: Float, y: Float, w: Float, h: Float, color: Int = 0xffc4686c.toInt()) {
        val frame = FRAMES.getOrNull(gun.frame - 1) ?: return
        val (joint, rise) = JOINTS.getOrNull(gun.frame - 1) ?: (0 to 0)
        val barrel = BARRELS.getOrNull(gun.barrel - 1)?.takeIf { joint > 0 }
        val wide = if (barrel != null) joint + barrel.w else frame.w
        val k = min(w / (wide * 1.17f), h / 28f)
        val base = y + h
        picture("frame${gun.frame}", x, base - frame.h * k, frame.w * k * 1.17f, frame.h * k, color)
        // Half a pixel over the frame, so that no gap shows between their soft edges.
        if (barrel != null) picture("barrel${gun.barrel}", x + (joint - .5f) * k * 1.17f, base - (frame.h + rise) * k, barrel.w * k * 1.17f, barrel.h * k, color)
    }

    /** The line under the gun. While he beats one after the other it has their number in front of it, and fills with them. */
    private fun Pen.chain(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val count = v[Field.Chain]
        val end = x + w
        if (count <= 0) {
            line(x, y, end, y, 0xff8e8886.toInt(), 5f)
            return
        }
        if (!picture("chain", x + 2f, y - 11f, 122f, 22f, GILT)) label("CHAIN", x + 2f, y + 9f, 26f, GILT, bold = true)
        val from = x + 134f + write("$count", x + 134f, y, 23.5f, GILT, wide = true) + 14f
        line(from, y, end, y, 0xff8e8886.toInt(), 5f)
        line(from, y, from + (end - from) * count.coerceAtMost(10) / 10, y, GILT, 7f)
    }

    private fun Pen.icon(name: String?, x: Float, y: Float, size: Float, strength: Int = 0xff) {
        if (name == null) return
        picture(name, x, y - size / 2, size, size)
        if (strength < 0xff) box(x, y - size / 2, size, size, (0xff - strength) shl 24 or 0x0c0505, 0f)
    }

    /** What he carries, in one column or, when it is open, in as many as it takes with the parts of all guns too. */
    private fun Pen.bag(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val title = grow(42f, 48f)
        plate("Item", x, y, 170f, title - 4f)
        // Where all of it shows already a tap has nothing to do.
        val small = !open && v[Field.Scene] > 0
        if (v[Field.Scene] > 0) {
            sign(x + w - title + 4f, y, title - 4f, plus = small)
            onTap(x, y, w, h) { open = !open }
        }
        write("${v[Field.Bagged]}/${v[Field.BagCap]}", x + w - title - 10f, y + title / 2 - 2f, title * .56f, PALE, RIGHT, wide = true)
        val from = y + title
        box(x, from, w, h - title, 0x80000000.toInt(), 0f)
        edge(x, from, w)
        // The parts of the gun in hand are above the small list, and it leaves out what he has none of.
        val rows = List(v[Field.BagRows].coerceIn(0, ROWS)) { Row(v, it) }
        val shown = if (!small) rows else rows.filter { it.count > 0 && !it.fitted }
        val columns = (w / 360f).toInt()
        val wide = w / columns
        val space = h - title - 16f
        val high = if (!small) min(grow(44f, 50f), space / ((shown.size + columns - 1) / columns).coerceAtLeast(1)) else space / (space / grow(38f, 46f)).toInt().coerceAtLeast(1)
        val room = (space / high + .5f).toInt() * columns
        // Where not all of them fit, the one that he can use now is always there.
        val first = (shown.indexOfFirst { it.index == v[Field.Chosen] } - room / 2).coerceIn(0, maxOf(0, shown.size - room))
        for ((n, row) in shown.drop(first).take(room).withIndex()) row(row, row.index == v[Field.Chosen], x + n / (room / columns) * wide, from + 12f + n % (room / columns) * high, wide, high)
    }

    /** One of the [Field.BagRows], as GamePanels::DIRGE_ROWS describes it. */
    private class Row(v: GamePanelFrame, val index: Int) {
        private val bits = v.values[Field.Points.ordinal + ROWS_AT + index]
        val number = bits and FITTED - 1
        val fitted = bits and FITTED != 0
        val count = bits ushr 16
    }

    private fun Pen.row(row: Row, chosen: Boolean, x: Float, y: Float, w: Float, h: Float) {
        val thing = item(row.number) ?: return
        if (chosen) {
            fill(0xffffffff.toInt())
            paint.shader = LinearGradient(x, 0f, x + w, 0f, 0xffa03020.toInt(), 0x30a03020, Shader.TileMode.CLAMP)
            canvas.drawRect(x + 4f, y, x + w - 4f, y + h - 2f, paint)
            paint.shader = null
        }
        val middle = y + h / 2 - 1f
        val color = if (chosen) Pen.INK else if (row.count > 0) PALE else FAINT
        icon(KIND_ICONS[thing.kind], x + 14f, middle, 34f)
        if (row.fitted) picture("fitted", x + 32f, middle, 18f, 17f)
        // The game gives no number for the parts of guns, of which there is one each.
        val count = if (thing.kind ushr 4 == PARTS_OF_GUNS && row.count < 2) 0f else write("${row.count}", x + w - 14f, middle, 23.5f, color, RIGHT, wide = true)
        write(thing.name, x + 60f, middle, 22f, color, room = w - 90f - count)
    }

    // ---- Below ----

    private fun Pen.counters(v: GamePanelFrame, y: Float, height: Float, perRow: List<Int>) {
        val all = listOf("Killchains" to "${v[Field.Killchains]}", "Accuracy" to "${v[Field.Accuracy]}%", "Critical Hits" to "${v[Field.Criticals]}") +
            List(v[Field.Tasks]) {
                val bits = v.values[Field.Points.ordinal + TASKS_AT + it]
                tasks.getOrElse(bits ushr 24) { "" } to "${bits ushr 12 and 0xfff}/${bits and 0xfff}"
            }
        val h = height - 6f
        val name = h * .48f
        val number = h * .56f
        for ((row, count) in perRow.withIndex()) {
            val cells = all.drop(perRow.take(row).sum()).take(count)
            // Each has the room that it needs, and an equal part of the rest.
            val needed = cells.map { (pictures.width(PLAIN, it.first) * name + pictures.width(WIDE, it.second) * number) / 11f * STRETCH + 44f }
            val room = WIDTH - 2 * EDGE - (count - 1) * 10f
            val rest = (room - needed.sum()) / count
            var x = EDGE
            val top = y + row * height
            for ((i, cell) in cells.withIndex()) {
                val w = if (rest >= 0) needed[i] + rest else needed[i] * room / needed.sum()
                box(x, top, w, h, 0x66000000, 0f)
                line(x, top + h, x + w, top + h, 0xff8f4644.toInt(), 3f)
                val value = write(cell.second, x + w - 12f, top + h / 2, number, Pen.INK, RIGHT, wide = true)
                write(cell.first, x + 12f, top + h / 2, name, ROSE, room = w - 38f - value)
                x += w + 10f
            }
        }
    }

    private fun Pen.goal(v: GamePanelFrame, y: Float, h: Float) {
        box(left, y, right - left, h, 0xff200a08.toInt(), 0f)
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(left, 0f, right, 0f, 0xff200a08.toInt(), 0xffa02a1c.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, y, right, y + h, paint)
        paint.shader = null
        line(left, y, right, y, 0xffb06a60.toInt(), 2f)
        val chapter = tasks.getOrElse(v[Field.Chapter]) { "" }
        val used = write(chapter, WIDTH - EDGE - 6f, y + h / 2, h * .36f, 0xffe8b8a8.toInt(), RIGHT, 420f)
        write(goal[1], EDGE + 6f, y + h / 2, h * .46f, Pen.INK, room = WIDTH - 2 * EDGE - 40f - used)
    }

    companion object {
        private const val WIDTH = GamePanelFit.WIDTH.toFloat()
        private const val EDGE = 18f

        /** Where the map ends and the gun begins. */
        private const val SPLIT = 744f

        /** The bit of the picture "goal" among the parts, which is the last of the textures in memory. */
        private const val GOAL_PART = 1 shl 8

        /** Where the level and the gil begin. */
        private const val RECORD = 966f

        /** His own guns, and how many values each has. */
        private const val GUNS = 3
        private const val GUN_SIZE = 4

        /** How wide the column with the other guns is. */
        private const val OTHERS = 176f

        private const val PARTS = 5
        private const val PARTS_OF_GUNS = 0x703
        private const val MARKS = 8
        private const val MARKS_AT = (GUNS + 1) * GUN_SIZE
        private const val TASKS_AT = MARKS_AT + MARKS
        private const val ROWS_AT = TASKS_AT + 4
        private const val ROWS = GamePanelFrame.POINT_COUNT - ROWS_AT
        private const val FITTED = 0x8000

        /** The map's picture, the frame in it, and the units to one of its pixels around the player. */
        private const val SIDE = 512f
        private const val BORDER_X = 32f
        private const val BORDER_Y = 16f
        private const val NEAR = 2.3f

        /** The pixels of the game's screen are wider than high. */
        private const val STRETCH = 1.12f

        private const val LETTERS = 512
        private val SIGNS = listOf(22 to 16, 23 to 16, 24 to 16, 8 to 176, 9 to 176, 10 to 176)
        private val PLAIN = Sheet("plain", "\u0001\u0002\u0003\u0004\u0005\u0006" + CharRange('!', 'z').joinToString(""), 32, 16, 16, shaped = true, gap = 2, space = 7)
        private val WIDE = Sheet("wide", CharRange('!', '~').joinToString(""), 42, 12, 16, shaped = true, gap = 1, space = 6)

        private val FRAMES = listOf(Cut("guns", 67, 105, 19, 20), Cut("guns", 87, 105, 30, 20), Cut("guns", 71, 85, 34, 20), Cut("guns", 3, 101, 63, 24), Cut("guns", 3, 73, 67, 26))

        /** Where the barrel begins in the first three frames, and how much higher than they its picture is. The others have none. */
        private val JOINTS = listOf(19 to 1, 28 to 1, 34 to 2)
        private val BARRELS = listOf(Cut("guns", 71, 75, 24, 10), Cut("guns", 6, 63, 50, 10), Cut("guns", 57, 63, 13, 10))

        private val CUTS = mapOf(
            "blade" to Cut("hud", 0, 0, 177, 23), "emblem" to Cut("hud", 0, 23, 70, 14), "tip" to Cut("hud", 70, 23, 56, 14),
            "hp" to Cut("hud", 0, 39, 23, 8), "chain" to Cut("hud", 64, 39, 44, 8), "orb" to Cut("hud", 238, 58, 18, 18),
            "pinleft" to Cut("hud", 176, 60, 8, 8), "pinright" to Cut("hud", 176, 68, 8, 8), "pintop" to Cut("hud", 61, 40, 2, 8),
            "glow" to Cut("hud", 206, 77, 50, 50), "scope" to Cut("hud", 86, 97, 15, 15), "bullet" to Cut("hud", 102, 97, 15, 15),
            "barrel" to Cut("hud", 118, 97, 15, 15), "frame" to Cut("hud", 134, 97, 15, 15), "use" to Cut("hud", 102, 113, 15, 15),
            "option" to Cut("hud", 118, 113, 15, 15), "accessory" to Cut("hud", 134, 113, 15, 15), "endless" to Cut("guns", 35, 20, 18, 13),
            "state1" to Cut("hud", 150, 97, 15, 15), "state2" to Cut("hud", 151, 112, 13, 16), "state3" to Cut("hud", 166, 113, 15, 15),
            "state4" to Cut("hud", 166, 97, 15, 15), "number0" to Cut("frame", 10, 80, 8, 11), "number1" to Cut("frame", 20, 80, 10, 11), "number2" to Cut("frame", 30, 80, 10, 11),
            "fitted" to Cut("frame", 27, 70, 10, 9), "ring" to Cut("frame", 58, 96, 14, 14), "rings" to Cut("frame", 77, 59, 16, 16), "dot" to Cut("frame", 104, 9, 11, 11),
        ) + FRAMES.mapIndexed { i, cut -> "frame${i + 1}" to cut } + BARRELS.mapIndexed { i, cut -> "barrel${i + 1}" to cut }

        private const val OPAQUE = 0xff shl 24

        /** The colours of a kind of materia: of the jewel, and of its light further out and further in. */
        private class Colours(val orb: Int, val outer: Int, val inner: Int)

        /** Fire, thunder, blizzard, cure, and two more that are white. */
        private val MATERIA = listOf(
            Colours(0xe06060, 0xff8a3c, 0xfff0c8), Colours(0xe0e060, 0xffe060, 0xfffff0), Colours(0x6060e0, 0x6a8cff, 0xe0ecff),
            Colours(0x60e0a0, 0x4cf0a0, 0xe0ffe8), Colours(0x808080, 0x9a9aff, 0xf0f0ff), Colours(0x808080, 0x9a9aff, 0xf0f0ff),
        )

        /** The abnormal states that the game has an icon for, in the order of its list. */
        private val AILMENTS = listOf(1 to "state1", 4 to "state4", 2 to "state2", 3 to "state3")

        private val SLOT_ICONS = listOf("frame", "barrel", "scope", "option", "accessory")

        /** The game's icon of a kind of item, by the upper half of the items' numbers. */
        private val KIND_ICONS = mapOf(
            0x6230 to "bullet", 0x6930 to "use", 0x7030 to "frame", 0x7031 to "barrel", 0x7032 to "scope", 0x7033 to "option",
            0x7034 to "accessory", 0x7035 to "frame",
        )

        private val MARK_PICTURES = listOf("ring", "ring", "rings", "dot")
        private val MARK_COLOURS = intArrayOf(0xff4040, 0xff4040, 0x4040ff, 0x40ff40)

        private val PALE = 0xffe4dedd.toInt()
        private val INK_SOFT = 0xffd8d8dc.toInt()
        private val SILVER = 0xffd2d2d6.toInt()
        private val FAINT = 0xff9a7c7a.toInt()
        private val STEEL = 0xff77777c.toInt()
        private val ROSE = 0xffd99896.toInt()
        private val CRIMSON = 0xff5e2323.toInt()
        private val GOLDEN = 0xffe8c890.toInt()
        private val GILT = 0xffe9b63c.toInt()
        private val SKY = 0xff93c4e6.toInt()
        private val LEAF = 0xffa9c78f.toInt()
    }
}
