// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.min

/**
 * Devil May Cry 3: the moves of the weapon in hand and of the style, each with its buttons, as far as the player has them.
 * The game shows these only in its menus. Above them are the mission, health, the devil trigger, what he has with him and
 * how far his style is. The pictures and the lettering are those of the game's menus.
 */
internal class DevilMayCryGauges : GameGauges() {
    /** A picture that is cut out of one of the game's. [soft] is how many of its pixels fade at the edge. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int, val soft: Int = 0)

    override val ofScene: Int get() = GamePanelNative.DISC_PART

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        textures[DIGITS.name]?.let { put(DIGITS.name, it) }
        for ((name, cut) in CUTS) textures[cut.from]?.let { put(name, cut(it, cut)) }
        for (sheet in SHEETS) textures["names$sheet"]?.let { names ->
            for (cell in 0 until CELLS) trimmed(names, cell * CELL)?.let { put(nameOf(sheet, cell), it) }
        }
        for (arm in ARMS.indices) textures["arm$arm"]?.let {
            put("arm$arm", Bitmap.createBitmap(it, 0, 0, PICTURE, PICTURE_HEIGHT))
            trimmed(it, PICTURE_NAME)?.let { name -> put("armname$arm", name) }
        }
        for (item in 0 until ITEMS) textures["item$item"]?.let { put("item$item", Bitmap.createBitmap(it, 28, 0, 200, PICTURE_HEIGHT)) }
        for (style in STYLES.indices) textures["style$style"]?.let {
            put("style$style", Bitmap.createBitmap(it, 18, 28, 76, 100))
            put("lamp$style", Bitmap.createBitmap(it, 70, 7, 20, 20))
        }
    }

    /** The name in the row from [y] on, without the empty part to its right. Null when there is none. */
    private fun trimmed(from: Bitmap, y: Int): Bitmap? {
        val height = min(CELL, from.height - y)
        val pixels = IntArray(from.width * height)
        from.getPixels(pixels, 0, from.width, 0, y, from.width, height)
        val end = pixels.indices.filter { pixels[it] ushr 24 >= 64 }.maxOfOrNull { it % from.width } ?: return null
        val start = pixels.indices.filter { pixels[it] ushr 24 >= 64 }.minOf { it % from.width }
        return Bitmap.createBitmap(from, start, y, end + 1 - start, height)
    }

    private fun cut(from: Bitmap, cut: Cut): Bitmap {
        if (cut.soft == 0) return Bitmap.createBitmap(from, cut.x, cut.y, cut.w, cut.h)
        val pixels = IntArray(cut.w * cut.h)
        from.getPixels(pixels, 0, cut.w, cut.x, cut.y, cut.w, cut.h)
        for (i in pixels.indices) {
            val x = i % cut.w
            val y = i / cut.w
            val edge = minOf(minOf(x, cut.w - 1 - x), minOf(y, cut.h - 1 - y), cut.soft)
            pixels[i] = pixels[i] and 0xffffff or ((pixels[i] ushr 24) * edge / cut.soft shl 24)
        }
        return Bitmap.createBitmap(pixels, cut.w, cut.h, Bitmap.Config.ARGB_8888)
    }

    override val bar = BarColours(GROUND, SILVER, EMBER)

    /** When the readings began, or -1 before that. */
    private var since = -1L

    /** Whether the game's pictures may still be loading. They come all together. */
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

    /** Whether the page is still empty. Without the pictures it would look different for a moment each time it comes. */
    internal fun empty(pictures: Pictures): Boolean = waiting && "circle" !in pictures

    override fun draws(pictures: Pictures): Set<Item> =
        if (empty(pictures)) emptySet() else setOf(Item.Health, Item.Magic, Item.Style, Item.Money)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        if (picture("wall", left, -220f, right - left, 1240f)) canvas.drawColor(0x73080304)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        if (empty(pictures)) return
        // The page is between 800 and about 1050 high. What there is beyond the least goes to the weapons and to the lists.
        val more = (bottom - top - GamePanelFit.HEIGHT).coerceIn(0f, 260f)
        val floor = bottom - 8f
        mission(v, top + 2f + more * .02f)
        var y = top + 100f + more * .05f
        health(v, y)
        y += 80f + more * .02f
        // Before the story gives it to him he has none, and the rest gets the room.
        if (v[Field.MagicCap] > 0) {
            trigger(v, y)
            y += 60f + more * .02f
        }
        val size = 104f + more * .32f
        arms(v, y, size)
        y += size + 6f

        val moves = DevilMove.all(v)
        weapon(v, y)
        list(moves.take(v[Field.Moves]), LEFT, y + TITLE, floor, v)
        val head = 100f + more * .12f
        val belt = 100f + more * .12f
        style(v, y + 2f, head)
        list(moves.drop(v[Field.Moves]), MIDDLE, y + head + 8f, floor - belt - 6f, v)
        items(v, floor - belt, belt)
    }

    private fun Pen.mission(v: GamePanelFrame, y: Float) {
        if (!picture("mission", LEFT - 14f, y, 384f, 96f)) label("MISSION ${v[Field.Scene]}", LEFT, y + 66f, 58f, SILVER, bold = true)
        val orbs = "${v[Field.Money]}"
        val start = RIGHT_EDGE - width(orbs, 60f)
        number(orbs, start, y + 18f, 60f)
        if (!picture("redorb", start - 88f, y + 16f, 80f, 60f)) disc(start - 44f, y + 46f, 24f, CRIMSON)
    }

    private fun Pen.width(text: String, height: Float): Float {
        val natural = pictures.width(DIGITS, text)
        return if (natural > 0) natural * height / DIGITS.height else text.length * height * .56f
    }

    /** Figures in the game's own, from [x] on. They all have the same width, so they stay in place while they change. */
    private fun Pen.number(text: String, x: Float, y: Float, height: Float) {
        if (pictures.text(canvas, DIGITS, text, x, y, DIGITS.width * height / DIGITS.height, height, 0)) return
        for ((i, c) in text.withIndex()) label("$c", x + (i + .5f) * height * .56f, y + height * .86f, height * .94f, SILVER, CENTER, bold = true)
    }

    /** The game's own bar, with a block for each 1000. Here it always has all of the width. */
    private fun Pen.health(v: GamePanelFrame, y: Float) {
        val count = (v[Field.Capacity] + 999) / 1000
        val color = if (v[Field.Health] * 4 <= v[Field.Capacity]) BLOOD else LIFE
        val k = 2.8f
        val from = LEFT + 36 * k
        val end = RIGHT_EDGE - 14 * k
        val step = (end - from) / count
        box(from - 6f, y + 4 * k, end - from + 10f, 14 * k, Pen.BLACK, 0f)
        for (i in 0 until count) {
            val x = from + i * step + 2f
            box(x, y + 6 * k, step - 4f, 10.4f * k, EMPTY, 6f)
            val w = (step - 4f) * (v[Field.Health] - i * 1000).coerceIn(0, 1000) / 1000
            if (w <= 0) continue
            box(x, y + 6 * k, w.coerceAtLeast(3f), 10.4f * k, color, 6f)
            box(x + 2f, y + 7.4f * k, (w - 4f).coerceAtLeast(1f), 2.6f * k, 0x4dffffff, 3f)
        }
        if ("rail" !in pictures) {
            stroke(STEEL, 4f)
            canvas.drawRoundRect(from - 5f, y + 4 * k, end + 5f, y + 18.4f * k, 6f, 6f, paint)
            label("HEALTH", LEFT, y + 12 * k + 9f, CAPTION, EMBER, bold = true, width = from - LEFT - 12f)
            return
        }
        for (i in 0 until count) {
            val start = from + i * step + if (i > 0) 7 * k else 0f
            val stop = from + (i + 1) * step - if (i + 1 < count) 7 * k else 0f
            picture("rail", start, y, stop - start, 23 * k)
            if (i > 0) picture("notch", from + i * step - 7 * k, y, 14 * k, 23 * k)
        }
        picture("head", LEFT, y - 5 * k, 36 * k, 40 * k)
        picture("cap", end, y - k, 14 * k, 25 * k)
    }

    /** An orb for each 1000, as in the game. The first three are what it takes to change his form. */
    private fun Pen.trigger(v: GamePanelFrame, y: Float) {
        val count = (v[Field.MagicCap] + 999) / 1000
        val out = v[Field.Triggered] != 0
        val middle = y + 27f
        label("DEVIL TRIGGER", LEFT + 104f, middle + 10f, CAPTION, if (out) FLAME else EMBER, bold = true)
        if (out || v[Field.Magic] >= NEEDED * 1000) button(DevilControl.DevilTrigger, v, LEFT + 324f, middle - 20f, 40f)
        val r = 24f
        for (i in 0 until count) {
            val x = LEFT + 440f + i * 78f
            disc(x, middle, r, Pen.BLACK)
            val part = (v[Field.Magic] - i * 1000).coerceIn(0, 1000)
            if (part > 0) {
                if (!picture(if (i < NEEDED) "yelloworb" else "goldorb", x - r, middle - r, 2 * r, 2 * r))
                    disc(x, middle, r * .9f, if (out) FLAME else if (i < NEEDED) YELLOW else GILT)
                // One that is filling comes out of the dark.
                if (part < 1000) disc(x, middle, r, (1000 - part) * 215 / 1000 shl 24 or 0x080304)
            }
            if (picture("thorns", x - r * 1.24f, middle - r * 1.27f, r * 2.48f, r * 2.54f)) continue
            stroke(STEEL, 3f)
            canvas.drawCircle(x, middle, r, paint)
        }
    }

    /** The two weapons for melee and the two guns, each at its own place. The one in hand is lit, and the button changes to the other. */
    private fun Pen.arms(v: GamePanelFrame, y: Float, h: Float) {
        val place = (RIGHT_EDGE - LEFT) / DevilArm.COUNT
        val arms = List(DevilArm.COUNT) { DevilArm(v, it) }
        for ((i, arm) in arms.withIndex()) {
            val x = LEFT + i * place
            if (arm.number >= 0) arm(arm, x, y, place - 8f, h)
            else if (!picture("ring", x + (place - 8f - h) / 2, y, h, h)) disc(x + place / 2 - 4f, y + h / 2, h * .4f, NOTHING)
        }
        // Only where there are two to change between.
        if (arms[1].number >= 0 && arms[0].number >= 0) button(DevilControl.OtherMelee, v, LEFT + place - 34f, y + h - 42f, 42f)
        if (arms[3].number >= 0 && arms[2].number >= 0) button(DevilControl.OtherGun, v, LEFT + 3 * place - 34f, y + h - 42f, 42f)
    }

    private fun Pen.arm(arm: DevilArm, x: Float, y: Float, w: Float, h: Float) {
        if (arm.inHand && !picture("brush", x, y + h * .24f, w, h * .56f)) box(x, y + 6f, w, h - 12f, 0xff4a1010.toInt(), 8f)
        val scale = min(w / PICTURE, h / PICTURE_HEIGHT)
        val left = x + (w - PICTURE * scale) / 2
        val top = y + (h - PICTURE_HEIGHT * scale) / 2
        if (!picture("arm${arm.number}", left, top, PICTURE * scale, PICTURE_HEIGHT * scale)) {
            label(ARMS[arm.number], x + w / 2, y + h / 2 + 12f, 34f, if (arm.inHand) INK else FAINT, CENTER, bold = true, width = w - 12f)
        } else if (!arm.inHand) {
            picture("arm${arm.number}", left, top, PICTURE * scale, PICTURE_HEIGHT * scale, SHADE)
        }
        // The first level is what every weapon has.
        if (arm.level in 1..2 && !picture("lv${arm.level + 1}", x + w - 54f, y + 2f, 52f, 42f))
            label("Lv${arm.level + 1}", x + w, y + 32f, 32f, SILVER, RIGHT, bold = true)
    }

    /** The name of the weapon that the list below is for. */
    private fun Pen.weapon(v: GamePanelFrame, y: Float) {
        val arm = (0 until DevilArm.COUNT).map { DevilArm(v, it) }.first { it.inHand }
        if (arm.number < 0) return
        if (!lettering("armname${arm.number}", LEFT, y, TITLE - 4f, 400f)) label(ARMS[arm.number], LEFT, y + 34f, 40f, SILVER, bold = true)
        line(LEFT, y + TITLE - 2f, LEFT + COLUMN, y + TITLE - 2f, CRIMSON, 3f)
    }

    private fun Pen.style(v: GamePanelFrame, y: Float, h: Float) {
        val style = v[Field.Style].coerceIn(STYLES.indices)
        val level = v[Field.StyleLevel].coerceIn(0, 2)
        val x = MIDDLE + h * .82f
        disc(MIDDLE + h * .38f, y + h * .5f, h * .4f, 0x2ee8d8d0)
        if (picture("style$style", MIDDLE, y, h * .76f, h)) {
            // A lamp for each level, in the emblem's holes. Two of the styles have none.
            if (style < 4) for (i in 0..level) picture("lamp$style", MIDDLE + (LAMPS[i].first - 10) * h / 100, y + (LAMPS[i].second - 10) * h / 100, h * .2f, h * .2f)
        } else {
            disc(MIDDLE + h * .38f, y + h / 2, h * .38f, STEEL)
            disc(MIDDLE + h * .38f, y + h / 2, h * .32f, COLOURS[style])
        }
        val line = y + h * .06f
        if (!lettering("stylename$style", x, line, h * .36f, 330f)) label(STYLES[style], x, line + h * .29f, 42f, SILVER, bold = true, width = 330f)
        if (!picture("lv${level + 1}", RIGHT_EDGE - 74f, line, 74f, h * .4f)) label("Lv${level + 1}", RIGHT_EDGE, line + h * .29f, 42f, SILVER, RIGHT, bold = true)

        val most = v[Field.ExperienceCap]
        val track = y + h * .52f
        val room = RIGHT_EDGE - x
        box(x - 3f, track - 3f, room + 6f, 24f, STEEL, 5f)
        box(x, track, room, 18f, Pen.BLACK, 3f)
        val filled = if (most > 0) room * v[Field.Experience].coerceIn(0, most) / most else room
        if (filled > 0) {
            box(x, track, filled.coerceAtLeast(3f), 18f, COLOURS[style], 3f)
            box(x, track + 3f, filled.coerceAtLeast(3f), 5f, 0x59ffffff, 0f)
        }
        val under = track + 58f
        if (most > 0) label("${v[Field.Experience]} / $most", RIGHT_EDGE, under, 34f, SILVER, RIGHT, bold = true)
        else label("MAX", RIGHT_EDGE, under, 34f, GILT, RIGHT, bold = true)
        label("EXPERIENCE", x, under - 3f, CAPTION, EMBER, bold = true)
    }

    /** A name in the game's lettering, [h] high, or lower where it would be wider than [most]. */
    private fun Pen.lettering(name: String, x: Float, y: Float, h: Float, most: Float): Boolean {
        val wide = pictures.widthOf(name) ?: return false
        val scale = min(h / CELL, most / wide)
        return picture(name, x, y + (h - CELL * scale) / 2, wide * scale, CELL * scale)
    }

    /** The rows are as large as there is room for all of them, and all names in a list have letters of the same size. */
    private fun Pen.list(moves: List<DevilMove>, x: Float, from: Float, to: Float, v: GamePanelFrame) {
        val shown = moves.filter { move -> moves.none { it.replaces(move) } }
        if (shown.isEmpty()) return
        val row = min(ROW, (to - from) / shown.size)
        val widest = shown.maxOf { pictures.widthOf(nameOf(it.sheet, it.cell)) ?: 0 }
        val letters = minOf(row - 1f, 56f, if (widest > 0) NAME_ROOM * CELL / widest else 56f)
        // Words keep their size, so only the buttons give way.
        val size = shown.minOf { move ->
            val words = move.input.sumOf { (WORDS[it]?.second ?: 0f).toDouble() }.toFloat()
            (INPUT_ROOM - words) / move.input.sumOf { heights(it, v).toDouble() }.toFloat()
        }.coerceAtMost(min(row - 3f, 54f))
        for ((i, move) in shown.withIndex()) {
            val y = from + i * row
            if (i > 0) line(x, y, x + COLUMN, y, 0x4cb8a09a, 1.5f)
            if (!lettering(nameOf(move.sheet, move.cell), x, y + (row - letters) / 2, letters, NAME_ROOM))
                label(move.name, x, y + row / 2 + 12f, min(36f, row - 3f), SILVER, bold = true, width = NAME_ROOM)
            input(move.input, x + NAME_ROOM + 12f, y + row / 2, size, v)
        }
    }

    /** What to press, from left to right, with buttons [k] high. DevilMove says what the letters stand for. */
    private fun Pen.input(input: String, from: Float, y: Float, k: Float, v: GamePanelFrame) {
        var x = from
        for (c in input) {
            val w = heights(c, v) * k + (WORDS[c]?.second ?: 0f)
            val control = CONTROLS[c]
            when {
                control != null -> button(control, v, x, y - k / 2, k)
                c == 'F' -> stick(x + w / 2, y, k, 0f, -1f)
                c == 'B' -> stick(x + w / 2, y, k, 0f, 1f)
                c == 'l' -> stick(x + w / 2, y, k, -1f, 0f)
                c == 'r' -> stick(x + w / 2, y, k, 1f, 0f)
                c == 'D' -> stick(x + w / 2, y, k, 0f, 0f)
                c == '+' -> {
                    line(x + w * .2f, y, x + w * .8f, y, FAINT, 4f)
                    line(x + w * .5f, y - w * .3f, x + w * .5f, y + w * .3f, FAINT, 4f)
                }
                c == '-' -> for (i in 0..2) disc(x + w * (.25f + i * .25f), y, 3.4f, EMBER)
                else -> WORDS[c]?.let { label(it.first, x + w / 2, y + 10f, CAPTION, EMBER, CENTER, bold = true, width = w - 12f) }
            }
            x += w
        }
    }

    /** How much room a part of an input takes, in heights of a button. A word has its own. */
    private fun heights(c: Char, v: GamePanelFrame): Float = CONTROLS[c]?.let { if (isShoulder(it.bit(v))) 1.5f else 1.04f } ?: when (c) {
        '+' -> .5f
        '-' -> .66f
        'F', 'B', 'l', 'r', 'D' -> .92f
        else -> 0f
    }

    /** The left stick, pushed to where [dx] and [dy] point, or to any side. */
    private fun Pen.stick(x: Float, y: Float, size: Float, dx: Float, dy: Float) {
        val r = size * .4f
        stroke(FAINT, 3f)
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

    private fun isShoulder(bit: Int) = bit < 4 || bit in 8..11

    /** The button that the player has for something now, [size] high. */
    private fun Pen.button(control: DevilControl, v: GamePanelFrame, x: Float, y: Float, size: Float) {
        val bit = control.bit(v)
        val name = BUTTONS[bit]
        val wide = if (isShoulder(bit)) size * 1.46f else size
        if (picture(name, x, y, wide, size)) return
        val r = size / 2
        if (isShoulder(bit)) {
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

    /** The things he can use, always at the same places. */
    private fun Pen.items(v: GamePanelFrame, y: Float, h: Float) {
        val counts = IntArray(ITEMS) { v.values[Field.Points.ordinal + DevilArm.COUNT + it] }
        val w = (RIGHT_EDGE - MIDDLE) / ITEMS
        for ((i, item) in BELT.withIndex()) {
            val x = MIDDLE + i * w
            val high = h * .72f
            val wide = high * 200 / PICTURE_HEIGHT
            if (!picture("item$item", x + (w - wide) / 2, y, wide, high)) {
                disc(x + w / 2, y + high / 2, high * .36f, STEEL)
                disc(x + w / 2, y + high / 2, high * .31f, THINGS[item])
                label(SHORT[item], x + w / 2, y + high / 2 + 10f, 28f, INK, CENTER, bold = true)
            }
            val text = "${counts[item]}"
            if (counts[item] == 0) {
                if (!picture("item$item", x + (w - wide) / 2, y, wide, high, SHADE)) disc(x + w / 2, y + high / 2, high * .37f, SHADE)
                label(text, x + w / 2, y + h - 4f, 36f, FAINT, CENTER, bold = true)
            } else {
                number(text, x + (w - width(text, 42f)) / 2, y + h - 40f, 42f)
            }
        }
    }

    companion object {
        /** After this time without the game's pictures the page comes without them. */
        const val WAIT_MS = 4000L

        private const val LEFT = 20f
        private const val COLUMN = 612f
        private const val MIDDLE = 656f
        private const val RIGHT_EDGE = 1260f
        private const val TITLE = 46f
        private const val ROW = 90f
        private const val NAME_ROOM = 318f
        private const val INPUT_ROOM = 282f
        private const val CAPTION = 27f

        /** The orbs of the devil trigger that it takes to change his form. */
        private const val NEEDED = 3

        /** The holes for the lamps in the picture of a style's emblem, whose height is 100. */
        private val LAMPS = arrayOf(34.5f to 34f, 46.5f to 36f, 54f to 48f)

        // The game's pictures of weapons and items have a line and the name below them.
        private const val PICTURE = 256
        private const val PICTURE_HEIGHT = 203
        private const val PICTURE_NAME = 224

        /** The rows of the pictures with the names of the moves. */
        private const val CELL = 32
        private const val CELLS = 8
        private val SHEETS = intArrayOf(21, 22, 23, 24, 25, 26, 27, 34, 35, 36, 37, 40, 41, 42, 43)

        private fun nameOf(sheet: Int, cell: Int) = "name$sheet.$cell"

        private const val ITEMS = 5

        /** The order on the page: the small vital star first. */
        private val BELT = intArrayOf(1, 0, 2, 3, 4)

        private val ARMS = arrayOf(
            "Rebellion", "Cerberus", "Agni & Rudra", "Nevan", "Beowulf", "Ebony & Ivory", "Shotgun", "Artemis", "Spiral", "Kalina Ann",
        )
        private val STYLES = arrayOf("Swordmaster", "Gunslinger", "Trickster", "Royalguard", "Quicksilver", "Doppelganger")
        private val SHORT = arrayOf("L", "S", "DT", "H2O", "Y")

        /** By the bits of the pad's word. */
        private val BUTTONS = arrayOf(
            "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square", "select", "l3", "r3", "start", "up", "right", "down", "left",
        )

        private val CONTROLS = mapOf(
            'T' to DevilControl.Melee, 'O' to DevilControl.Style, 'X' to DevilControl.Jump, 'S' to DevilControl.Gun, 'L' to DevilControl.LockOn,
        )
        /** With the room they take. */
        private val WORDS = mapOf('a' to ("AIR" to 62f), 'h' to ("HOLD" to 92f), 'm' to ("MASH" to 94f), 'w' to ("WALL" to 90f))
        private val SIDES = listOf(0f to -1f, 0f to 1f, 1f to 0f, -1f to 0f)

        private val GROUND = 0xff120809.toInt()
        private val SILVER = 0xffe2ddd8.toInt()
        private val EMBER = 0xffe88a56.toInt()
        private val CRIMSON = 0xffb3201c.toInt()
        private val STEEL = 0xff77726f.toInt()
        private val EMPTY = 0xff2b2223.toInt()
        private val FAINT = 0xffa79b97.toInt()
        private val LIFE = 0xff58b35a.toInt()
        private val BLOOD = 0xffe0352b.toInt()
        private val YELLOW = 0xffd8d24a.toInt()
        private val FLAME = 0xffff5a4a.toInt()
        private val GILT = 0xfff0c860.toInt()
        private val SHADE = 0x9c120809.toInt()
        private const val NOTHING = 0x40181012

        /** The colours the game has for its styles. */
        private val COLOURS = intArrayOf(
            0xffb8453c.toInt(), 0xff4a5cc0.toInt(), 0xffb99a5c.toInt(), 0xff4f9a56.toInt(), 0xffc8465c.toInt(), 0xffc98a2c.toInt(),
        )
        private val THINGS = intArrayOf(
            0xff2f9a3a.toInt(), 0xff2f7a36.toInt(), 0xff8a3cc0.toInt(), 0xff5a86c8.toInt(), 0xffb0a42c.toInt(),
        )

        private val CUTS = mapOf(
            "wall" to Cut("ground", 0, 78, 512, 300),
            "mission" to Cut("mission", 40, 86, 320, 92, 12),
            "redorb" to Cut("gauges", 14, 86, 50, 37),
            "goldorb" to Cut("gauges", 221, 154, 31, 31),
            "brush" to Cut("brush", 1, 4, 254, 67),
            "lv1" to Cut("levels", 0, 68, 34, 28),
            "lv2" to Cut("levels", 34, 68, 35, 28),
            "lv3" to Cut("levels", 69, 68, 37, 28),
            "head" to Cut("gauges", 120, 41, 36, 40),
            "rail" to Cut("gauges", 162, 46, 10, 23),
            "notch" to Cut("gauges", 173, 46, 14, 23),
            "cap" to Cut("gauges", 208, 45, 14, 25),
            "thorns" to Cut("gauges", 212, 107, 40, 41),
            "ring" to Cut("gauges", 0, 148, 107, 108),
            "yelloworb" to Cut("gauges", 221, 194, 31, 31),
            "stylename0" to Cut("styles0", 4, 200, 166, 36),
            "stylename1" to Cut("styles0", 4, 42, 146, 36),
            "stylename2" to Cut("styles0", 4, 119, 120, 36),
            "stylename3" to Cut("styles3", 4, 42, 170, 36),
            "stylename4" to Cut("styles3", 3, 120, 150, 36),
            "stylename5" to Cut("styles3", 4, 205, 190, 36),
            "circle" to Cut("buttons", 8, 8, 32, 32),
            "triangle" to Cut("buttons", 57, 8, 32, 32),
            "square" to Cut("buttons", 104, 8, 32, 32),
            "cross" to Cut("buttons", 153, 8, 32, 32),
            "r1" to Cut("buttons", 3, 57, 42, 29),
            "r2" to Cut("buttons", 53, 57, 42, 29),
            "l1" to Cut("buttons", 3, 106, 42, 29),
            "l2" to Cut("buttons", 53, 106, 42, 29),
            "r3" to Cut("buttons", 103, 52, 38, 41),
            "l3" to Cut("buttons", 103, 100, 38, 41),
            "select" to Cut("buttons", 0, 157, 48, 26),
            "start" to Cut("buttons", 48, 155, 48, 28),
            "right" to Cut("buttons", 147, 50, 43, 43),
            "up" to Cut("buttons", 195, 50, 43, 43),
            "down" to Cut("buttons", 147, 98, 43, 43),
            "left" to Cut("buttons", 194, 98, 43, 43),
        )

        /** The figures of the game's own display. What is beside them in that picture is not used. */
        private val DIGITS = Sheet("gauges", "01234:/56789", 7, 24, 39, shaped = true, gap = 1)
    }
}
