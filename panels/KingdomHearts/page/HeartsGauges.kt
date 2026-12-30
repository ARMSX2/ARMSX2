// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RadialGradient
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Kingdom Hearts: the party in the game's own round gauges, and beside them what its menus have: the magic on the shortcuts, the
 * things that each of them carries and wears, and what the journal counts. A tap on one of the party shows his things.
 */
internal class HeartsGauges : GameGauges() {
    /** The portraits and the world's name go with the scene, and nothing on the disc does. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART.inv()
    override fun stays(name: String): Boolean = !name.startsWith("face") && name != "title"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        putAll(textures)
        textures["menu"]?.let { put("gold", shaded(it, 0xffe8b030.toInt(), 0xffc04a10.toInt())) }
    }

    /** The digits of the menus in the colours that the game gives munny, from their upper to their lower edge. */
    private fun shaded(from: Bitmap, above: Int, below: Int): Bitmap {
        val pixels = IntArray(from.width * DIGITS_HEIGHT)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, DIGITS_HEIGHT)
        for (i in pixels.indices) {
            val k = (i / from.width).toFloat() / DIGITS_HEIGHT
            var color = pixels[i] and (0xff shl 24)
            for (bit in intArrayOf(16, 8, 0)) {
                val a = above ushr bit and 0xff
                val b = below ushr bit and 0xff
                color = color or ((a + (b - a) * k).toInt() shl bit)
            }
            pixels[i] = color
        }
        return Bitmap.createBitmap(pixels, from.width, DIGITS_HEIGHT, Bitmap.Config.ARGB_8888)
    }

    override val bar = BarColours(0xff0a0a22.toInt(), TEXT, SKY)

    /** Whose things the page shows: a place in the party. */
    private var whose = 0

    /** Whether the list of what he carries has the room of the other lists. */
    private var whole = false

    private var from: FloatArray? = null
    private var names = emptyList<String>()

    private fun read(pictures: Pictures) {
        val rows = pictures.numbers("names")
        if (rows === from) return
        from = rows
        names = List((rows?.size ?: 0) / NAME_SIZE) { text(rows!!, it * NAME_SIZE) }
    }

    private fun text(from: FloatArray, at: Int): String =
        String(CharArray(NAME_SIZE * 4) { (from[at + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    /** One of the party as the reading has him. */
    private class Member(v: GamePanelFrame, val place: Int) {
        private val values = IntArray(MEMBER_SIZE) { v.values[Field.Points.ordinal + MEMBERS_AT + place * MEMBER_SIZE + it] }
        val health = values[0] ushr 16
        val capacity = values[0] and 0xffff
        val magic = values[1] ushr 16
        val magicCap = values[1] and 0xffff
        val who = values[2] and 0xff
        val face = values[2] ushr 8 and 0xf
        val level = values[2] ushr 16
        val charge = values[3]
        val next = values[4]
        val strength = values[5] ushr 16
        val defence = values[5] and 0xffff
        val weapon = values[6] and 0xff
        val worn = list(7)
        val items = list(9)
        val low = values[2] and DANGER != 0

        /** The things in the places of a list, without the empty places. */
        private fun list(at: Int): List<Int> = List(SLOTS) { values[at + it / 4] ushr it % 4 * 8 and 0xff }.filter { it != 0 }
    }

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Party, Item.Foe)

    override fun Pen.ground() {
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(0f, top - 80f, 0f, bottom, 0xff07071a.toInt(), 0xff181a4a.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, top - 80f, right, bottom, paint)
        paint.shader = null
        // The lines that the game has over the picture behind its menus.
        var y = top - 80f
        while (y < bottom) {
            box(left, y, right - left, 2f, 0x30000000, 0f)
            y += 6f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val party = (0 until PARTY).filter { v[Field.Members] ushr it and 1 != 0 }.map { Member(v, it) }
        val sora = party.firstOrNull() ?: return
        val shown = party.firstOrNull { it.place == whose } ?: sora
        val head = grow(92f, 118f)
        val foot = grow(92f, 118f)
        heading(v, top, head)
        counts(v, bottom - foot, foot)

        val from = top + head + 14f
        val height = bottom - foot - 14f - from
        val large = if (party.size == 1) height else height * .56f
        first(sora, EDGE, from, SPLIT - EDGE, large, shown === sora)
        if (party.size > 1) {
            val y = from + large + 12f
            val h = height - large - 12f
            val gap = 14f
            val w = (SPLIT - EDGE - gap * (party.size - 2)) / (party.size - 1)
            for ((i, member) in party.drop(1).withIndex()) companion(member, EDGE + i * (w + gap), y, w, h, shown === member)
        }
        lists(v, shown, SPLIT + 24f, from, WIDTH - EDGE - SPLIT - 24f, height)
    }

    // ---- The lettering ----

    /** Writes in the letters of the game's menus. [y] is the middle of the line and [h] the height of a capital. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = TEXT, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        stretch: Float = 1f,
    ): Float {
        // A cell has 18 by 12 pixels, of which a capital has 9 rows. The game makes it higher than wide.
        val cell = h / 9f * 12f
        val natural = pictures.width(LETTERS, text) * cell * SLIM * stretch / LETTERS.width
        if (natural > 0) {
            val k = min(1f, room / natural)
            val at = when (align) {
                RIGHT -> x - natural * k
                CENTER -> x - natural * k / 2
                else -> x
            }
            if (pictures.text(canvas, LETTERS, text, at, y - cell * .5f, cell * SLIM * stretch * k, cell, color)) return natural * k
        }
        label(text, x, y + h * .5f, h * 1.36f, color, align, width = room)
        return min(room, paint.measureText(text))
    }

    /** How wide a text gets with capitals of [h]. */
    private fun Pen.width(text: String, h: Float): Float {
        val natural = pictures.width(LETTERS, text)
        if (natural > 0) return natural * h / 9f * 12f * SLIM / LETTERS.width
        paint.textSize = h * 1.36f
        return paint.measureText(text)
    }

    /** Writes a number in the slanted digits of the menus. [x] is its right edge. The game makes them wider than they are on the sheet. */
    private fun Pen.digits(text: String, x: Float, y: Float, h: Float) {
        val k = h / (DIGITS_HEIGHT - 2)
        val wide = k * DIGIT_WIDE
        var at = x
        for (ch in text.reversed()) {
            val (left, right) = DIGITS[ch - '0']
            at -= DIGIT_STEP * wide
            if (!pictures.part(canvas, "gold", left, 1, right, DIGITS_HEIGHT - 1, at, y - h / 2, (right - left) * wide, h)) {
                label(text, x, y + h * .5f, h * 1.3f, ORANGE, RIGHT, bold = true)
                return
            }
        }
    }

    /** A part of the sheet with the menus' signs, in one colour. */
    private fun Pen.sign(cut: Cut, x: Float, y: Float, h: Float, color: Int): Boolean =
        pictures.part(canvas, cut.sheet, cut.x, cut.y, cut.x + cut.w, cut.y + cut.h, x - cut.w * h / cut.h / 2, y - h / 2, cut.w * h / cut.h, h, color)

    // ---- The edges ----

    /** The name of the room and of the world, as in the head of the game's menu, and between them the one he is after. */
    private fun Pen.heading(v: GamePanelFrame, y: Float, h: Float) {
        band(y, h)
        line(left, y + h, right, y + h, GLOW, 4f)
        val middle = y + h / 2
        box(EDGE + 6f, middle - h * .26f, 5f, h * .52f, ORANGE, 0f)
        box(EDGE + 16f, middle - h * .26f, 5f, h * .52f, ORANGE, 0f)
        val place = String(CharArray(PLACE_SIZE * 4) { (v.values[Field.Points.ordinal + it / 4] ushr it % 4 * 8 and 0xff).toChar() })
        write(place.substringBefore('\u0000').trim(), EDGE + 38f, middle, h * .38f, ORANGE, room = 560f)
        val title = h * .92f
        picture("title", WIDTH - EDGE - title * TITLE_WIDE, y + h * .04f, title * TITLE_WIDE, title)
        val until = WIDTH - EDGE - title * TITLE_WIDE - 20f
        if (v[Field.FoeCapacity] > 0) foe(v[Field.FoeHealth], v[Field.FoeCapacity], SPLIT - 96f, until, middle, h * .46f)
    }

    /**
     * The bar that the game has for the one he is after: 300 points long at most, and what is more lies over it in other colours.
     * Like the game's it has no number.
     */
    private fun Pen.foe(health: Int, capacity: Int, x: Float, until: Float, y: Float, h: Float) {
        val tag = h * 1.9f
        val rim = h * .14f
        val point = (until - x - tag - rim * 5) / FOE_LAYER
        val length = min(capacity, FOE_LAYER) * point
        box(x - rim, y - h / 2 - rim, tag + rim * 2, h + rim * 2, 0xff34343e.toInt(), 0f)
        box(x, y - h / 2, tag, h, 0xff020203.toInt(), 0f)
        write("HP", x + tag / 2, y, h * .62f, GREEN, CENTER, stretch = 1.25f)
        val from = x + tag + rim
        box(from, y - h / 2 - rim, length + rim * 4, h + rim * 2, 0xff34343e.toInt(), 0f)
        box(from + rim, y - h / 2, length + rim * 2, h, 0xff020203.toInt(), 0f)
        for ((i, colours) in FOE_COLOURS.withIndex()) {
            val part = min(health - i * FOE_LAYER, FOE_LAYER)
            if (part <= 0) break
            fill(0xffffffff.toInt())
            paint.shader = LinearGradient(0f, y - h * .34f, 0f, y + h * .34f, colours.first, colours.second, Shader.TileMode.CLAMP)
            canvas.drawRect(from + rim * 2, y - h * .34f, from + rim * 2 + max(3f, part * point), y + h * .34f, paint)
            paint.shader = null
        }
    }

    private fun Pen.band(y: Float, h: Float) {
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(0f, y, 0f, y + h, 0xff03030c.toInt(), 0xff14143c.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, y, right, y + h, paint)
        paint.shader = null
    }

    /** His munny, and what the journal counts: the marks of each trinity that they have learned, and the puppies. */
    private fun Pen.counts(v: GamePanelFrame, y: Float, h: Float) {
        band(y, h)
        line(left, y, right, y, GLOW, 4f)
        val middle = y + h / 2 + 2f
        if (!sign(MUNNY, EDGE + 46f, middle + 2f, 22f, RUST)) write("munny", EDGE + 4f, middle, 20f, RUST)
        digits("${v[Field.Money]}", EDGE + 312f, middle, 30f)

        val found = List(TRINITIES.size) {
            val value = v.values[Field.Points.ordinal + TRINITIES_AT + it]
            if (value == 0) "" else "${value ushr 16}/${value and 0xffff}"
        }
        val widths = found.map { MARK + if (it.isEmpty()) 0f else 8f + width(it, 24f) }
        val first = EDGE + 336f
        val end = WIDTH - EDGE - 268f
        val gap = (end - first - widths.sum()) / found.size
        var x = first
        for ((i, text) in found.withIndex()) {
            trinity(x + MARK / 2, middle, if (text.isEmpty()) 0xff34345a.toInt() else TRINITIES[i])
            if (text.isNotEmpty()) write(text, x + MARK + 8f, middle, 24f)
            x += widths[i] + gap
        }
        val paw = sign(PAW, end + 30f, middle, 34f, RUST)
        write("Puppies", end + if (paw) 50f else 14f, middle, 24f, TEAL)
        write("${v[Field.Secrets]}/${v[Field.SecretsCap]}", WIDTH - EDGE - 2f, middle, 24f, TEXT, RIGHT, 122f)
    }

    /** A mark of the ground in its colour, as the journal has it, or three rounds without the disc's pictures. */
    private fun Pen.trinity(x: Float, y: Float, color: Int) {
        if (sign(TRINITY, x, y, MARK * 1.15f, color)) return
        val r = MARK * .27f
        disc(x, y - MARK * .24f, r, color)
        disc(x - MARK * .26f, y + MARK * .2f, r, color)
        disc(x + MARK * .26f, y + MARK * .2f, r, color)
    }

    // ---- The gauges ----

    /** A ring's part from one angle to another, clockwise in degrees from the left, and the straight end that a long gauge has. */
    private fun Pen.ring(x: Float, y: Float, inner: Float, outer: Float, from: Float, until: Float, tail: Float, tailFrom: Float = 0f) {
        path.rewind()
        val first = min(from, RING)
        val last = min(until, RING)
        if (last > first) {
            val steps = max(2, ((last - first) / 4f).toInt())
            for (i in 0..steps) {
                val a = Math.toRadians((180 + first + (last - first) * i / steps).toDouble())
                val px = x + cos(a).toFloat() * outer
                val py = y + sin(a).toFloat() * outer
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            for (i in steps downTo 0) {
                val a = Math.toRadians((180 + first + (last - first) * i / steps).toDouble())
                path.lineTo(x + cos(a).toFloat() * inner, y + sin(a).toFloat() * inner)
            }
            path.close()
        }
        if (tail > tailFrom) {
            path.moveTo(x - tailFrom, y + inner)
            path.lineTo(x - tail, y + inner)
            path.lineTo(x - tail, y + outer)
            path.lineTo(x - tailFrom, y + outer)
            path.close()
        }
    }

    /** Fills a ring from its inner to its outer colour, and its straight end in the same way. */
    private fun Pen.shine(x: Float, y: Float, inner: Float, outer: Float, until: Float, tail: Float, near: Int, far: Int) {
        fill(0xffffffff.toInt())
        ring(x, y, inner, outer, 0f, until, 0f)
        paint.shader = RadialGradient(x, y, outer, intArrayOf(near, near, far), floatArrayOf(0f, inner / outer, 1f), Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        if (tail > 0) {
            ring(x, y, inner, outer, 0f, 0f, tail)
            paint.shader = LinearGradient(0f, y + inner, 0f, y + outer, near, far, Shader.TileMode.CLAMP)
            canvas.drawPath(path, paint)
        }
        paint.shader = null
    }

    /**
     * The game's gauge, [r] large, with the portrait in its middle. Health is the inner ring and magic the outer one. Both begin on
     * the left and go round, five degrees for a point of health and thirty for one of magic, and what is more than three
     * quarters goes on in a straight line, for which there is [room] on the left.
     */
    private fun Pen.gauge(m: Member, x: Float, y: Float, r: Float, room: Float) {
        val u = r / 65f
        // The gauge of the one who is played has a wider ring for the magic than the others.
        val own = m.place == 0
        val inner = if (own) 48f else 52f
        val within = if (own) 46f else 51f
        val hole = if (own) HOLE else 38f
        val healthStep = min((if (own) 5.2f else 5.8f) * u, room / max(1f, m.capacity - RING / HEALTH_ANGLE))
        val magicStep = min(28f * u, room / max(1f, m.magicCap - RING / MAGIC_ANGLE))
        fun tail(points: Float, angle: Float, step: Float) = max(0f, points - RING / angle) * step
        val capTail = tail(m.capacity.toFloat(), HEALTH_ANGLE, healthStep)
        val magicTail = tail(m.magicCap.toFloat(), MAGIC_ANGLE, magicStep)
        disc(x, y, (hole - .5f) * u, 0xff241c22.toInt())
        ring(x, y, inner * u, RIM * u, 0f, m.magicCap * MAGIC_ANGLE, magicTail)
        edge(u)
        ring(x, y, hole * u, within * u, 0f, m.capacity * HEALTH_ANGLE, capTail)
        edge(u)
        if (m.low) shine(x, y, hole * u, within * u, m.capacity * HEALTH_ANGLE, capTail, 0xffa80c08.toInt(), 0xff3a0a10.toInt())
        val magic = m.magic.toFloat()
        shine(x, y, inner * u, RIM * u, magic * MAGIC_ANGLE, tail(magic, MAGIC_ANGLE, magicStep), 0xff2f86e4.toInt(), 0xff4a40bc.toInt())
        if (m.charge > 0 && m.magicCap > 0) {
            // How far the next point has come back runs along the outer edge.
            shine(x, y, (RIM - 4f) * u, RIM * u, min(m.charge.toFloat(), m.magicCap * MAGIC_ANGLE), 0f, 0xffffa000.toInt(), 0xffff8a00.toInt())
        }
        val health = m.health.toFloat()
        shine(x, y, hole * u, within * u, health * HEALTH_ANGLE, tail(health, HEALTH_ANGLE, healthStep), 0xffb6d800.toInt(), 0xff1f9c2e.toInt())
        for (i in 1 until m.magicCap) {
            if (i * MAGIC_ANGLE <= RING) {
                val a = Math.toRadians((180 + i * MAGIC_ANGLE).toDouble())
                val dx = cos(a).toFloat() * u
                val dy = sin(a).toFloat() * u
                line(x + dx * inner, y + dy * inner, x + dx * RIM, y + dy * RIM, 0xff10142a.toInt(), 2.4f * u)
            } else {
                val at = x - (i - RING / MAGIC_ANGLE) * magicStep
                line(at, y + inner * u, at, y + RIM * u, 0xff10142a.toInt(), 2.4f * u)
            }
        }
        // The one who is played has three portraits side by side: as ever, hit, and in danger.
        val name = "face${m.place}"
        val width = pictures.widthOf(name) ?: 0
        val frames = if (own) 3 else 1
        val side = width / frames
        val face = m.face.coerceIn(0, frames - 1)
        val size = 76f * u
        if (side == 0 || !pictures.part(canvas, name, face * side, 0, (face + 1) * side, side, x - size / 2, y - size / 2, size, size)) {
            write(NAMES.getOrElse(m.who) { "" }.take(1), x, y, 22f * u, TEXT, CENTER)
        }
    }

    /** The black edge and the empty inside of the ring that was made last. */
    private fun Pen.edge(u: Float) {
        stroke(Pen.BLACK, 4.5f * u)
        canvas.drawPath(path, paint)
        fill(EMPTY)
        canvas.drawPath(path, paint)
    }

    /** A number with its most, in the colours of the menu's table. */
    private fun Pen.amount(tag: String, now: Int, most: Int, x: Float, y: Float, w: Float, h: Float, color: Int) {
        val start = write(tag, x, y + h * .08f, h * .6f, color, stretch = 1.25f)
        val small = max(h * .62f, 24f)
        // Without the game's lettering there is not always room for how much it is at most.
        val end = if (start + width("/$most", small) + width("$now", h) * 1.1f + 10f > w) 0f else write("/$most", x + w, y + h * .1f, small, color, RIGHT)
        write("$now", x + w - end - 2f, y, h, color, RIGHT, w - end - start - 8f, stretch = 1.1f)
    }

    /** The large gauge of the one who is played, with his numbers. */
    private fun Pen.first(m: Member, x: Float, y: Float, w: Float, h: Float, chosen: Boolean) {
        card(x, y, w, h, chosen)
        val r = min(h * .5f - 14f, w * .27f)
        val cx = x + w - r - 20f
        val cy = y + h / 2
        gauge(m, cx, cy, r, cx - x - 26f)
        val from = x + 22f
        val until = cx - r - 26f
        // The straight end of a long gauge passes below the numbers.
        val below = cy + r * HOLE / RIM - 8f
        val row = min((below - y - 12f) / 4, 88f)
        val first = below - row * 3.5f
        val size = min(row * .6f, 56f)
        val level = write("${m.level}", until, first, size * .9f, YELLOW, RIGHT, stretch = 1.1f)
        val tag = write("LV", until - level - 8f, first + size * .1f, size * .5f, YELLOW, RIGHT, stretch = 1.25f)
        write(NAMES.getOrElse(m.who) { "" }, from, first, size * .8f, TEXT, room = until - level - tag - 26f - from)
        amount("HP", m.health, m.capacity, from, first + row, until - from, size, if (m.low) RED else GREEN)
        amount("MP", m.magic, m.magicCap, from, first + row * 2, until - from, size, BLUE)
        next(m, from, first + row * 3, until - from, size * .74f)
        onTap(x, y, w, h, holds = false) { whose = m.place }
    }

    /** The experience to the next level. */
    private fun Pen.next(m: Member, x: Float, y: Float, w: Float, h: Float) {
        val tag = write("Next", x, y, h * .8f, YELLOW)
        write("${m.next}", x + w, y, h, TEXT, RIGHT, w - tag - 14f)
    }

    private fun Pen.companion(m: Member, x: Float, y: Float, w: Float, h: Float, chosen: Boolean) {
        card(x, y, w, h, chosen)
        val row = min(h * .15f, 56f)
        val below = y + h - 10f - row * 2
        val r = min((below - y - 20f) / 2, w * .27f)
        val cx = x + w - r - 14f
        val cy = y + r + 14f
        gauge(m, cx, cy, r, cx - x - 16f)
        val left = x + 16f
        val room = cx - r - 10f - left
        val size = grow(30f, 36f)
        write(NAMES.getOrElse(m.who) { "" }, left, y + 36f, size, TEXT, room = room)
        val tag = write("LV", left, y + 40f + size * 1.6f, size * .62f, YELLOW, stretch = 1.25f)
        write("${m.level}", left + tag + 6f, y + 38f + size * 1.6f, size, YELLOW, room = room - tag - 6f)
        val number = min(row * .74f, 34f)
        val half = (w - 32f) * .56f
        amount("HP", m.health, m.capacity, left, below + row * .5f, half, number, if (m.low) RED else GREEN)
        amount("MP", m.magic, m.magicCap, left + half + 14f, below + row * .5f, w - 32f - half - 14f, number, BLUE)
        next(m, left, below + row * 1.5f, w - 32f, number * .85f)
        onTap(x, y, w, h, holds = false) { whose = m.place }
    }

    private fun Pen.card(x: Float, y: Float, w: Float, h: Float, chosen: Boolean) {
        box(x, y, w, h, 0xb3080814.toInt(), 22f)
        stroke(if (chosen) 0xffd83018.toInt() else 0xff2a2c78.toInt(), if (chosen) 4f else 3f)
        canvas.drawRoundRect(x, y, x + w, y + h, 22f, 22f, paint)
    }

    // ---- The lists ----

    /** A thing on a list with how often he has it. */
    private class Row(val item: Int, val count: Int)

    private fun Pen.lists(v: GamePanelFrame, m: Member, x: Float, y: Float, w: Float, h: Float) {
        val items = m.items.groupingBy { it }.eachCount().map { Row(it.key, it.value) }
        val worn = (listOf(m.weapon) + m.worn).filter { it != 0 }.map { Row(it, 1) }
        val head = grow(40f, 48f)
        val heads = if (whole) 2 else 3
        val space = h - heads * head - (heads - 1) * 10f
        val lines = if (whole) 0 else SHORTCUTS
        val most = (space / if (whole) 42f else grow(48f, 54f)).toInt()
        // What he wears has the last row for his strength. When there is too much of both, what he carries keeps three rows.
        val itemRows = min(max(items.size, 1), max(most - lines - worn.size - 1, 3))
        val wornRows = min(worn.size + 1, most - lines - itemRows)
        val count = lines + wornRows + itemRows
        val row = min(space / count, grow(62f, 76f))
        val gap = min((h - heads * head - count * row) / (heads - 1), 30f)
        var at = y
        if (!whole) {
            window("SHORTCUT", null, SHORTCUT, 0xff64442e.toInt(), 0xffd08848.toInt(), x, at, w, head, row, lines) { i, ry ->
                val value = v.values[Field.Points.ordinal + SHORTCUTS_AT + i]
                val color = if (value and READY != 0) TEXT else FAINT
                val button = if (value == 0) FAINT else BUTTON_COLOURS[i]
                if (!sign(BUTTONS[i], x + 48f, ry, row * .5f, button)) write("△□✕".substring(i, i + 1), x + 48f, ry, letters(row), button, CENTER)
                write(if (value == 0) "---" else names.getOrElse(value and 0xffff) { "" }, x + 84f, ry, letters(row), color, room = w - 120f)
            }
            at += head + row * lines + gap
        }
        val name = NAMES.getOrElse(m.who) { "" }
        window("ITEMS", name, ITEMS, 0xff3e5c48.toInt(), 0xff4cdc6c.toInt(), x, at, w, head, row, itemRows) { i, ry ->
            thing(items, i, itemRows, x, ry, w, row)
        }
        at += head + row * itemRows + gap
        window("Equipment", name, null, FRAME, SKY, x, at, w, head, row, wornRows) { i, ry ->
            if (i < wornRows - 1) thing(worn, i, wornRows - 1, x, ry, w, row) else powers(m, x, ry, w, letters(row))
        }
        // Two short lists have nothing more to show.
        if (whole || items.size > itemRows || worn.size + 1 > wornRows) onTap(x, y, w, h, holds = false) { whole = !whole }
    }

    /** How high the capitals are in a row of a list. */
    private fun letters(row: Float) = (row * .48f).coerceIn(24f, 28f)

    private fun Pen.powers(m: Member, x: Float, y: Float, w: Float, h: Float) {
        for ((i, power) in listOf("STR" to m.strength, "DEF" to m.defence).withIndex()) {
            val from = x + 38f + i * (w - 60f) / 2
            val tag = write(power.first, from, y, h * .8f, TEAL, stretch = 1.1f)
            write("${power.second}", from + tag + 14f, y, h, TEXT)
        }
    }

    /** Row [i] of a list that has [rows] of them. The last one says how many more there are. */
    private fun Pen.thing(list: List<Row>, i: Int, rows: Int, x: Float, y: Float, w: Float, h: Float) {
        val size = letters(h)
        val row = list.getOrNull(i)
        if (i == rows - 1 && list.size > rows) {
            write("+ ${list.size - i}", x + w / 2, y, size, SKY, CENTER)
            return
        }
        if (row == null) {
            write("---", x + 84f, y, size, FAINT)
            return
        }
        sign(iconOf(row.item), x + 48f, y, min(h * .56f, 36f), LEAF)
        write(names.getOrElse(FIRST_ITEM + row.item) { "" }, x + 84f, y, size, TEXT, room = w - (if (row.count > 1) 190f else 110f))
        if (row.count > 1) write("x${row.count}", x + w - 34f, y, size, YELLOW, RIGHT)
    }

    /** One of the game's command windows: a head with its name, and rows that are cut on the left and round on the right. */
    private fun Pen.window(
        title: String, owner: String?, word: Cut?, frame: Int, lettering: Int, x: Float, y: Float, w: Float, head: Float, row: Float, rows: Int,
        line: (Int, Float) -> Unit,
    ) {
        path.rewind()
        path.moveTo(x, y + head)
        path.lineTo(x, y + 14f)
        path.quadTo(x, y, x + 14f, y)
        path.lineTo(x + w - 14f, y)
        path.quadTo(x + w, y, x + w, y + 14f)
        path.lineTo(x + w, y + head)
        path.close()
        fill(frame)
        canvas.drawPath(path, paint)
        val cut = x + (if (owner == null) w * .62f else w * .56f)
        path.rewind()
        path.moveTo(x + 5f, y + head - 4f)
        path.lineTo(x + 5f, y + 16f)
        path.quadTo(x + 5f, y + 5f, x + 16f, y + 5f)
        path.lineTo(cut, y + 5f)
        path.lineTo(cut - head * .5f, y + head - 4f)
        path.close()
        fill(DARK)
        canvas.drawPath(path, paint)
        val middle = y + head / 2
        val drawn = word != null && sign(word, x + 20f + word.w * head * .31f / word.h, middle, head * .62f, lettering)
        if (!drawn) {
            write(title, x + 22f, middle, head * .56f, lettering)
        }
        if (owner != null) write(owner, x + w - 24f, middle, head * .56f, TEXT, RIGHT, w * .4f)
        for (i in 0 until rows) {
            val ry = y + head + i * row
            box(x, ry, w, row, frame, 0f)
            path.rewind()
            path.moveTo(x + 9f, ry + row - 2f)
            path.lineTo(x + 9f, ry + row * .4f)
            path.lineTo(x + 9f + row * .3f, ry + 2f)
            val r = row / 2 - 2f
            path.lineTo(x + w - 6f - r, ry + 2f)
            for (a in -80..90 step 10) path.lineTo(x + w - 6f - r + cos(Math.toRadians(a.toDouble())).toFloat() * r, ry + row / 2 + sin(Math.toRadians(a.toDouble())).toFloat() * r)
            path.close()
            fill(DARK)
            canvas.drawPath(path, paint)
            line(i, ry + row / 2)
        }
    }

    /** A part of one of the game's sheets. */
    private class Cut(val sheet: String, val x: Int, val y: Int, val w: Int, val h: Int)

    companion object {
        const val WIDTH = 1280f
        private const val EDGE = 24f
        private const val SPLIT = 736f

        // The values in Points, as GamePanels.h has them.
        private const val PARTY = 3
        private const val PLACE_SIZE = 6
        private const val SHORTCUTS_AT = 6
        private const val SHORTCUTS = 3
        private const val READY = 0x10000
        private const val DANGER = 0x1000
        private const val MEMBERS_AT = 9
        private const val MEMBER_SIZE = 11
        private const val SLOTS = 8
        private const val TRINITIES_AT = MEMBERS_AT + PARTY * MEMBER_SIZE
        private const val FIRST_ITEM = 30
        private const val NAME_SIZE = 6

        // How the game's gauges run.
        private const val RING = 270f
        private const val RIM = 63f
        private const val HOLE = 33.5f
        private const val HEALTH_ANGLE = 5f
        private const val MAGIC_ANGLE = 30f

        private const val MARK = 32f
        private const val TITLE_WIDE = 104f / 56

        private const val TEXT = 0xffd2d4dc.toInt()
        private const val FAINT = 0xff62647c.toInt()
        private const val ORANGE = 0xfff6993a.toInt()
        private const val RUST = 0xffa84a34.toInt()
        private const val TEAL = 0xff3f8fd0.toInt()
        private const val SKY = 0xff6f9cff.toInt()
        private const val GLOW = 0xff4c4cf0.toInt()
        private const val YELLOW = 0xffd2d23c.toInt()
        private const val GREEN = 0xff4cc45c.toInt()
        private const val BLUE = 0xff7a86f0.toInt()
        private const val RED = 0xffff5a3c.toInt()
        private const val LEAF = 0xff58b89a.toInt()
        private const val FRAME = 0xff24407c.toInt()
        private const val DARK = 0xff0a0912.toInt()
        private const val EMPTY = 0xff181b2a.toInt()

        /** The lettering of the menus. The first cell is a square, and the signs have the order of the game's own codes. */
        private val LETTERS = Sheet(
            "letters", "\u0000" + "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!?&%+-x/*.,\u0000:;\u0000\u0000\u0000\u0000'", 14, 18, 12,
            shaped = true, gap = 2, space = 9,
        )
        private const val SLIM = .8f

        /** Where the ten slanted digits are in the first rows of the menus' sheet. */
        private const val DIGITS_HEIGHT = 19
        private const val DIGIT_STEP = 15f
        private const val DIGIT_WIDE = 1.17f
        private val DIGITS = listOf(3 to 20, 28 to 39, 47 to 64, 68 to 85, 92 to 107, 113 to 129, 136 to 151, 158 to 172, 178 to 195, 201 to 216)

        private val PAW = Cut("marks", 7, 3, 25, 28)
        private val TRINITY = Cut("marks", 38, 2, 29, 28)
        private val MUNNY = Cut("menu", 2, 111, 50, 13)
        private val SHORTCUT = Cut("words", 0, 55, 81, 10)
        private val ITEMS = Cut("words", 0, 33, 48, 10)
        private val BUTTONS = listOf(Cut("words", 90, 108, 17, 17), Cut("words", 108, 108, 17, 17), Cut("words", 73, 108, 15, 17))
        private val BUTTON_COLOURS = intArrayOf(0xff4cc8a0.toInt(), 0xffe08ac0.toInt(), 0xff7aa0f0.toInt())

        /** The sign that the game has beside a thing, by its number. */
        private fun iconOf(item: Int): Cut = when (item) {
            in 17..80 -> Cut("menu", 61, 89, 18, 18)
            in 81..102 -> Cut("menu", 80, 89, 18, 18)
            in 103..118 -> Cut("menu", 101, 89, 18, 18)
            in 119..134 -> Cut("menu", 121, 89, 18, 18)
            in 135..141 -> Cut("menu", 141, 89, 18, 18)
            in 142..145 -> Cut("menu", 41, 89, 18, 18)
            in 1..16 -> Cut("menu", 1, 89, 18, 18)
            else -> Cut("menu", 21, 89, 18, 18)
        }

        /** The layers of the foe's bar, each with its upper and its lower colour. */
        private const val FOE_LAYER = 300
        private val FOE_COLOURS = listOf(
            0xff3ea615.toInt() to 0xff001f00.toInt(), 0xffa6a600.toInt() to 0xff151500.toInt(), 0xffb17d00.toInt() to 0xff2a1500.toInt(),
            0xffd8688b.toInt() to 0xff400924.toInt(), 0xffa064b5.toInt() to 0xff341942.toInt(),
        )

        private val TRINITIES = intArrayOf(0xff3a4ce0.toInt(), 0xffe02a2a.toInt(), 0xff2ab43c.toInt(), 0xffe8c820.toInt(), 0xffe8e8f0.toInt())
        private val NAMES = listOf("Sora", "Donald", "Goofy", "Tarzan", "Pooh", "Aladdin", "Ariel", "Jack", "Peter Pan", "Beast")
    }
}
