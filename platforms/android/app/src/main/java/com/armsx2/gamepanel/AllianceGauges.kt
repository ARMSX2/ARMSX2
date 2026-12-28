// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.i18n.I18n
import kotlin.math.max
import kotlin.math.min

/**
 * Marvel: Ultimate Alliance: the explored part of the level with the game's marks, what there is to do, the four heroes, and the
 * powers of the one the first player leads. With more than one player it stays the same, because it has all heroes anyway.
 */
internal class AllianceGauges : GameGauges() {
    /** The heroes' faces, banners and icons, and their names. */
    override val ofScene: Int get() = HEROES_PART or changing

    override fun stays(name: String): Boolean = name in ALWAYS

    override val changing: Int get() = MAP_PART or GOALS_PART

    override fun painted(v: GamePanelFrame): Int = v[Field.Unexplored]

    override val ofMap: List<Field> get() = listOf(Field.Scene, Field.East, Field.North, Field.Facing, Field.Turned, Field.Nearby)

    /** Whether the map shows only what is around the player. */
    private var near = false
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        return false
    }


    /** Whether all goals are up, in the place of the map. */
    private var listing = false

    override fun reset() {
        listing = false
    }

    /**
     * Takes the dark edge off the letters, so that they can have any colour with the edge behind them, and gives the signs of the map
     * the colours that the game has for them. Both are white in the game's pictures.
     */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        putAll(textures)
        textures["letters"]?.let { sheet ->
            // Where the edge was something hardly visible stays, because a letter's place goes by what is in the picture.
            put("letters", changed(sheet) { max(it.ushr(24).coerceAtMost(1), (it and 0xff) * (it ushr 24) / 255) shl 24 or 0xffffff })
            put("edges", changed(sheet) { it and (0xff shl 24) })
        }
        textures["display"]?.let { sheet ->
            for (mark in Mark.entries) {
                val sign = Bitmap.createBitmap(sheet, mark.spot.left, mark.spot.top, mark.spot.width, mark.spot.height)
                put(mark.name, changed(sign) { times(it, mark.color) })
            }
        }
    }

    private inline fun changed(image: Bitmap, change: (Int) -> Int): Bitmap {
        val pixels = IntArray(image.width * image.height)
        image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
        for (i in pixels.indices) pixels[i] = change(pixels[i])
        return Bitmap.createBitmap(pixels, image.width, image.height, Bitmap.Config.ARGB_8888)
    }

    /** A colour as seen through another one. */
    private fun times(color: Int, by: Int): Int {
        var product = color and (0xff shl 24)
        for (shift in intArrayOf(0, 8, 16)) product = product or ((color ushr shift and 0xff) * (by ushr shift and 0xff) / 255 shl shift)
        return product
    }

    /**
     * The game loads the faces of a level only when it draws its own rings for the first time. So these have to stay until the page
     * has the faces, or it would never get them.
     */
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        add(Item.Money)
        if ("heroes" in pictures) addAll(listOf(Item.Party, Item.Magic))
        if ("map" in pictures && !listing) add(Item.Map)
    }

    override val bar = BarColours(NIGHT, LIGHT, SKY)

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        gradient(left, top, right, bottom, DEEP, NIGHT)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        header(v)
        val head = top + HEAD + GAP
        val foot = bottom - EDGE - POWERS * grown()
        val wide = MAP_WIDE
        if (listing) {
            goals(v, EDGE, head, wide, foot - GAP - head, all = true)
        } else {
            val high = GOALS * grown()
            val hasMap = "map" in pictures
            val split = if (hasMap) foot - GAP - high else head
            if (hasMap) map(v, EDGE, head, wide, split - GAP - head)
            goals(v, EDGE, split, wide, foot - GAP - split, all = !hasMap)
        }
        val x = EDGE + wide + GAP
        val card = (foot - head - TEAM * GAP) / TEAM
        for (i in 0 until TEAM) hero(v, i, x, head + i * (card + GAP), END - x, card)
        for (i in 0 until POWER_COUNT) {
            val w = (END - EDGE - (POWER_COUNT - 1) * GAP) / POWER_COUNT
            power(v, i, EDGE + i * (w + GAP), foot, w, bottom - EDGE - foot)
        }
    }

    /** How much higher the strips are in a higher page. */
    private fun Pen.grown(): Float = grow(1f, 1.18f)

    // ---- The upper edge ----

    private fun Pen.header(v: GamePanelFrame) {
        band(0f, top, GamePanelFit.WIDTH.toFloat(), HEAD, BAND_DARK, BAND)
        line(0f, top + HEAD, GamePanelFit.WIDTH.toFloat(), top + HEAD, SKY, 5f)
        headline(line("goals", 0, LINE).ifEmpty { "ULTIMATE ALLIANCE" }, EDGE + 4, top + 8, HEAD - 14, 860f)
        val coins = "%,d".format(java.util.Locale.ROOT, v[Field.Money])
        // The box that the game shows them in when they change.
        val size = HEAD - 8
        val wide = 330f
        val x = END - wide
        box(x, top + 7, wide - size * .7f, size - 6, STEEL, 4f)
        box(x + 5, top + 12, wide - size * .7f, size - 16, Pen.BLACK, 0f)
        if (!part(COINS, END - size, top + 4, size)) disc(END - size / 2, top + HEAD / 2, size * .4f, YELLOW)
        words(coins, END - size - 8, top + (HEAD - 48) / 2, 48f, YELLOW, wide - size - 24, Pen.RIGHT)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        panel(x, y, w, h)
        val place = pictures.numbers("mapat") ?: return
        val pixels = place[STEP]
        val wide = place[ACROSS] * pixels
        val high = place[DOWNWARDS] * pixels
        val room = min(w, h) - 2 * MARGIN
        val whole = min((w - 2 * MARGIN) / wide, (h - 2 * MARGIN) / high)
        val close = room / NEAR
        val isNear = near && close > whole
        val k = if (isNear) close else min(whole, room / LEAST_WIDE)
        val east = v[Field.East].toFloat()
        val north = v[Field.North].toFloat()
        // The player in the middle and what is near him turned like the game's small map, or all that is explored, which stands still.
        val view = if (isNear) MapView(x + w / 2, y + h / 2, east, north, k, turn.degrees)
        else MapView(x + w / 2, y + h / 2, place[WEST] + wide / 2, place[NORTH] - high / 2, k, 0f)
        canvas.save()
        canvas.clipRect(x + 4, y + 4, x + w - 4, y + h - 4)
        rotated(view.turn, view.x, view.y) {
            picture("map", view.x + (place[WEST] - view.east) * k, view.y - (place[NORTH] - view.north) * k, wide * k, high * k)
        }
        // The first ones are the most important and are drawn last.
        for (i in min(v[Field.Nearby], MARK_COUNT) - 1 downTo 0) {
            val value = v.values[Field.Points.ordinal + MARKS_AT + i]
            val mark = Mark.entries.getOrNull(value ushr 28) ?: continue
            val markEast = (value shl 4 shr 18) * PLACE_STEP
            val markNorth = (value shl 18 shr 18) * PLACE_STEP
            var px = view.across(markEast, markNorth)
            var py = view.down(markEast, markNorth)
            val rim = MARK / 2 + 6
            if (mark.waits) {
                px = px.coerceIn(x + rim, x + w - rim)
                py = py.coerceIn(y + rim, y + h - rim)
            }
            mark(mark, px, py)
        }
        if (isNear) northAtEdge(view, w, h)
        arrow(view.across(east, north), view.down(east, north), v[Field.Facing] + view.turn)
        canvas.restore()
        frame(x, y, w, h)
        if (close > whole) {
            if (!isNear) // there the walls would be behind it
                words(I18n.get("secondScreen.gauges.tapZoom"), x + PAD, y + h - HINT - 8, HINT, FAINT, w / 2)
            onTap(x, y, w, h, holds = false) { near = !near }
        }
    }

    private fun Pen.mark(mark: Mark, x: Float, y: Float) {
        val k = MARK / max(mark.spot.width, mark.spot.height)
        val w = mark.spot.width * k
        val h = mark.spot.height * k
        if (!picture(mark.name, x - w / 2, y - h / 2, w, h)) {
            disc(x, y, MARK * .32f, Pen.BLACK)
            disc(x, y, MARK * .25f, mark.color)
        }
    }

    /** Where the player is and looks, in the green that the game has for the first one. */
    private fun Pen.arrow(x: Float, y: Float, facing: Float) = rotated(facing, x, y) {
        path.rewind()
        path.moveTo(x, y - 30)
        path.lineTo(x + 18, y + 12)
        path.lineTo(x, y + 24)
        path.lineTo(x - 18, y + 12)
        path.close()
        stroke(Pen.BLACK, 10f)
        canvas.drawPath(path, paint)
        fill(GREEN)
        canvas.drawPath(path, paint)
        disc(x, y + 2, 7f, Pen.BLACK)
    }

    // ---- What there is to do ----

    private fun Pen.goals(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, all: Boolean) {
        panel(x, y, w, h)
        band(x + 4, y + 4, w - 8, TITLE, SKY_DARK, SKY)
        val count = v[Field.Goals].coerceIn(0, GOAL_COUNT)
        words("OBJECTIVES", x + PAD, y + 6, TITLE - 4, LIGHT, w * .6f)
        // Not all of them fit below the map.
        if (count > 1 || listing) {
            words(if (listing) "MAP" else "ALL $count", x + w - PAD, y + 6, TITLE - 4, LIGHT, w * .3f, Pen.RIGHT)
            onTap(x, y, w, h, holds = false) { listing = !listing }
        }
        if (count == 0) {
            words("NONE", x + PAD, y + TITLE + 14, TEXT, FAINT)
            return
        }
        var at = y + TITLE + 12
        val end = y + h - 8
        for (i in 0 until count) {
            val state = v.values[Field.Points.ordinal + GOALS_AT + i]
            val most = state and 0xff
            val done = if (most > 0) "${state ushr 8 and 0xff}/$most" else ""
            val lines = wrapped(line("goals", 2 + 2 * i, LINE), TEXT, w - 2 * PAD, 4)
            val size = TEXT * LEADING
            if (at + TEXT > end) break
            val extra = state and EXTRA != 0
            words(line("goals", 1 + 2 * i, LINE).ifEmpty { "OBJECTIVE ${i + 1}" }, x + PAD, at, TEXT, if (extra) FAINT_SKY else YELLOW, w - 2 * PAD - if (done.isEmpty()) 0f else 120f)
            if (done.isNotEmpty()) words(done, x + w - PAD, at, TEXT, YELLOW, 110f, Pen.RIGHT)
            at += size
            for (text in lines) {
                if (at + TEXT > end) break
                words(text, x + PAD, at, TEXT, LIGHT, w - 2 * PAD)
                at += size
            }
            at += TEXT * .4f
            if (!all) break
        }
    }

    // ---- The heroes ----

    private fun Pen.hero(v: GamePanelFrame, index: Int, x: Float, y: Float, w: Float, h: Float) {
        fun value(what: Hero) = v.values[Field.Points.ordinal + index * Hero.entries.size + what.ordinal]
        val level = value(Hero.LEVEL) and 0xff
        if (level == 0) {
            panel(x, y, w, h)
            direction(index, x + PAD + 40, y + h / 2, 30f)
            return
        }
        val gauges = value(Hero.GAUGES)
        val down = gauges and DOWN != 0
        val led = v[Field.Selected] == index
        panel(x, y, w, h)
        picture("banner$index", x + 4, y + 4, w - 8, h - 8)
        box(x + 4, y + 4, w - 8, h - 8, if (led) SHADE_LED else SHADE, 0f)

        // The face in the ring that it has in the game's own display, with the direction that chooses the hero.
        val ring = min(h - 10, RING)
        val rx = x + 8
        val ry = y + (h - ring) / 2
        if (!part(RING_SPOT, rx, ry, ring)) disc(rx + ring / 2, ry + ring / 2, ring / 2, STEEL)
        val face = ring * .79f
        if (!round("face$index", rx + (ring - face) / 2, ry + (ring - face) / 2, face)) disc(rx + ring / 2, ry + ring / 2, face / 2, NIGHT)
        if (down) disc(rx + ring / 2, ry + ring / 2, face / 2, RED_DOWN)
        momentum(gauges and 0xff, gauges ushr 8 and 0xff, value(Hero.COLOUR), rx, ry, ring)
        direction(index, rx + ring - ring * .13f, ry + ring - ring * .19f, ring * .19f)

        val left = rx + ring + 16
        val edge = x + w - PAD - 2
        val row = (h - 14) / 4
        val text = min(row * 1.08f, 44f)
        val name = line("heroes", index, NAME).ifEmpty { "HERO ${index + 1}" }
        // Points that wait to be spent on powers.
        val points = value(Hero.LEVEL) ushr 8
        val taken = 120 + if (points > 0) POINTS_WIDE else 0f
        headline(name, left, y + 6, min(row * 1.25f, 52f), edge - left - taken)
        if (points > 0) words("+$points", edge - 120, y + 6 + (row - text) / 2, text, GREEN, POINTS_WIDE - 8, Pen.RIGHT)
        words("LV $level", edge, y + 6 + (row - text) / 2, text, if (led) YELLOW else LIGHT, 112f, Pen.RIGHT)

        val start = y + 8 + row
        gauge(value(Hero.HEALTH), left, start, edge, row, RED_BAR, if (down) "KO" else null)
        gauge(value(Hero.ENERGY), left, start + row, edge, row, BLUE_BAR, null)
        experience(value(Hero.TO_NEXT), value(Hero.PROGRESS), left, start + 2 * row, edge, row)
        frame(x, y, w, h, if (led) GREEN else STEEL)
    }

    /** Which of the directional buttons chooses the hero. */
    private fun Pen.direction(index: Int, x: Float, y: Float, size: Float) {
        disc(x, y, size, Pen.BLACK)
        disc(x, y, size - 3, STEEL_DARK)
        canvas.save()
        canvas.rotate(TURNS[index], x, y)
        path.rewind()
        path.moveTo(x, y - size * .66f)
        path.lineTo(x + size * .6f, y + size * .36f)
        path.lineTo(x - size * .6f, y + size * .36f)
        path.close()
        fill(LIGHT)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** What is left of how much, in the game's bar for it. */
    private fun Pen.gauge(value: Int, x: Float, y: Float, end: Float, row: Float, look: Look, instead: String?) {
        val now = value ushr 16
        val most = value and 0xffff
        val text = min(row * 1.06f, 42f)
        val numbers = 172f
        val w = end - numbers - 12 - x
        val high = row * .62f
        val up = y + (row - high) / 2
        box(x - 3, up - 3, w + 6, high + 6, Pen.BLACK, 4f)
        val filled = if (now <= 0 || most <= 0) 0f else max(6f, w * min(now, most) / most)
        val part = if (most > 0) min(1f, now.toFloat() / most) else 0f
        if (filled > 0) {
            val until = look.spot.left + max(1, (look.spot.width * part).toInt())
            if (!pictures.part(canvas, "display", look.spot.left, look.spot.top, until, look.spot.bottom, x, up, filled, high)) box(x, up, filled, high, look.color, 0f)
        }
        words(instead ?: "$now/$most", end, y + (row - text) / 2, text, if (instead != null || now * 4 <= most) look.low else LIGHT, numbers, Pen.RIGHT)
    }

    private fun Pen.experience(missing: Int, progress: Int, x: Float, y: Float, end: Float, row: Float) {
        val text = min(row * 1.0f, 40f)
        if (missing <= 0) return
        val w = end - 172 - 12 - x
        val high = row * .3f
        val up = y + (row - high) / 2
        box(x - 3, up - 3, w + 6, high + 6, Pen.BLACK, 4f)
        box(x, up, max(4f, w * progress / 1000), high, GOLD, 2f)
        words("%,d XP".format(java.util.Locale.ROOT, missing), end, y + (row - text) / 2, text, GOLD, 172f, Pen.RIGHT)
    }

    /** The momentum, which an xtreme power needs, around the face, and the gauge that only some heroes have, such as a rage. */
    private fun Pen.momentum(percent: Int, own: Int, color: Int, x: Float, y: Float, size: Float) {
        if (percent > 0) arc(x + size / 2, y + size / 2, size * .455f, percent / 100f, if (percent == 100) YELLOW else GOLD, size * .07f)
        if (own > 0 && color != 0) arc(x + size / 2, y + size / 2, size * .385f, own / 100f, color or (0xff shl 24), size * .05f)
    }

    /** Part of a circle, clockwise from its top. */
    private fun Pen.arc(x: Float, y: Float, radius: Float, part: Float, color: Int, width: Float) {
        val steps = max(2, (part * 48).toInt())
        path.rewind()
        for (i in 0..steps) {
            val angle = Math.PI * 2 * part * i / steps
            val px = x + (radius * Math.sin(angle)).toFloat()
            val py = y - (radius * Math.cos(angle)).toFloat()
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, width)
        canvas.drawPath(path, paint)
    }

    // ---- The powers ----

    private fun Pen.power(v: GamePanelFrame, index: Int, x: Float, y: Float, w: Float, h: Float) {
        val led = v[Field.Selected]
        val state = v.values[Field.Points.ordinal + POWERS_AT + index]
        val there = state and THERE != 0
        val ready = state and READY != 0
        panel(x, y, w, h)
        val ring = min(h - 12, 112f)
        val rx = x + 6
        val ry = y + (h - ring) / 2
        if (!part(if (there && ready) SMALL_RING else DARK_RING, rx, ry, ring)) disc(rx + ring / 2, ry + ring / 2, ring / 2, if (ready) STEEL else STEEL_DARK)
        val icon = ring * .68f
        val inset = (ring - icon) / 2
        disc(rx + ring / 2, ry + ring / 2, ring * .39f, if (there) BUTTON_COLOURS[index] else NIGHT)
        // The game has the button itself in the place of a power that is not there yet.
        if (!there) {
            part(BUTTONS[index], rx + inset, ry + inset, icon)
            return
        }
        if (!round("power$led$index", rx + inset, ry + inset, icon)) disc(rx + ring / 2, ry + ring / 2, icon / 2, SKY_DARK)
        if (!ready) disc(rx + ring / 2, ry + ring / 2, icon / 2, SHADE_DOWN)
        val badge = ring * .44f
        part(BUTTONS[index], rx + ring - badge * .9f, ry + ring - badge, badge)

        val left = rx + ring + 10
        val room = x + w - 6 - left
        val size = 38f
        val lines = wrapped(line("powers", led * POWER_COUNT + index, NAME).ifEmpty { "POWER ${index + 1}" }, size, room, 2)
        val row = size * LEADING
        var at = y + (h - row * 3) / 2 + if (lines.size == 1) row / 2 else 0f
        for (text in lines) {
            words(text, left, at, size, if (ready) LIGHT else FAINT, room)
            at += row
        }
        val cost = state ushr 8
        if (index == XTREME) {
            val gauges = v.values.getOrElse(Field.Points.ordinal + led * Hero.entries.size + Hero.GAUGES.ordinal) { 0 } and 0xff
            words(if (gauges >= 100) "READY" else "$gauges%", left, at, size, if (gauges >= 100) YELLOW else GOLD, room)
        } else if (cost > 0) {
            words("$cost Energy", left, at, size, if (ready) FAINT_SKY else LOW, room)
        }
    }

    // ---- What the game's pictures are drawn with ----

    private fun Pen.panel(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, PANEL, 6f)
        frame(x, y, w, h)
    }

    /** The steel edge of the game's menus, with a light and a dark side. */
    private fun Pen.frame(x: Float, y: Float, w: Float, h: Float, color: Int = STEEL) {
        line(x + 2, y + 2, x + w - 2, y + 2, color, 4f)
        line(x + 2, y + 2, x + 2, y + h - 2, color, 4f)
        val dark = if (color == STEEL) STEEL_DARK else color
        line(x + 2, y + h - 2, x + w - 2, y + h - 2, dark, 4f)
        line(x + w - 2, y + 2, x + w - 2, y + h - 2, dark, 4f)
    }

    private fun Pen.band(x: Float, y: Float, w: Float, h: Float, from: Int, to: Int) = gradient(x, y, x + w, y + h, from, to)

    /** A rectangle that goes from one colour to another, downwards. */
    private fun Pen.gradient(x: Float, y: Float, right: Float, bottom: Float, from: Int, to: Int) {
        fill(Pen.INK)
        paint.shader = LinearGradient(0f, y, 0f, bottom, from, to, Shader.TileMode.CLAMP)
        canvas.drawRect(x, y, right, bottom, paint)
        paint.shader = null
    }

    /** One part of the sheet with the game's own display, as large as it fits into a square. */
    private fun Pen.part(spot: Spot, x: Float, y: Float, size: Float): Boolean {
        val k = size / max(spot.width, spot.height)
        val w = spot.width * k
        val h = spot.height * k
        return pictures.part(canvas, "display", spot.left, spot.top, spot.right, spot.bottom, x + (size - w) / 2, y + (size - h) / 2, w, h)
    }

    /** A picture of a face or of a power, which is a circle in a square. */
    private fun Pen.round(name: String, x: Float, y: Float, size: Float): Boolean {
        if (name !in pictures) return false
        canvas.save()
        path.rewind()
        path.addCircle(x + size / 2, y + size / 2, size * .485f, Path.Direction.CW)
        canvas.clipPath(path)
        picture(name, x, y, size, size)
        canvas.restore()
        return true
    }

    /** A headline in the game's large letters, which are all capitals, [size] high from its upper left corner. */
    private fun Pen.headline(text: String, x: Float, y: Float, size: Float, width: Float, color: Int = 0) {
        val capitals = text.uppercase(java.util.Locale.ROOT).filter { it == ' ' || it in CAPITALS.characters }
        val natural = pictures.width(CAPITALS, capitals) * size / CAPITALS.height
        val k = if (natural > width) width / natural else 1f
        if (!pictures.text(canvas, CAPITALS, capitals, x, y, size * k * CAPITALS.width / CAPITALS.height, size, color))
            label(text.uppercase(java.util.Locale.ROOT), x, y + size * .8f, max(size * .8f, LEAST), if (color == 0) LIGHT else color, bold = true, width = width)
    }

    /**
     * Text in the game's small letters, [size] high with room above and below. [x] is where it begins or, aligned to the right, where it
     * ends. The letters are wide, so they get narrower before they get smaller.
     */
    private fun Pen.words(
        text: String, x: Float, y: Float, size: Float, color: Int, width: Float = Float.MAX_VALUE, align: Paint.Align = Paint.Align.LEFT,
    ) {
        val natural = wide(text, size)
        val k = if (natural > width) width / natural else 1f
        val high = if (k < NARROWEST) size * k / NARROWEST else size
        val left = if (align == Paint.Align.RIGHT) x - natural * k else x
        val up = y + (size - high) / 2
        val cell = size * k * SQUEEZE * LETTERS.width / LETTERS.height
        val drawn = pictures.text(canvas, EDGES, text, left, up, cell, high, 0) && pictures.text(canvas, LETTERS, text, left, up, cell, high, color)
        if (!drawn) label(text, x, y + size * .74f, max(size * .8f, LEAST), color, align, bold = true, width = width)
    }

    private fun Pen.wide(text: String, size: Float): Float {
        val wide = pictures.width(EDGES, text)
        return if (wide > 0) wide * size * SQUEEZE / LETTERS.height else text.length * size * .46f
    }

    /** A text in lines that are not wider than [width], at most [most] of them. What does not fit stays in the last one. */
    private fun Pen.wrapped(text: String, size: Float, width: Float, most: Int): List<String> {
        val lines = ArrayList<String>()
        for (word in text.split(' ', '\n').filter { it.isNotEmpty() }) {
            val longer = if (lines.isEmpty()) word else "${lines.last()} $word"
            if (lines.isNotEmpty() && (lines.size == most || wide(longer, size) <= width)) lines[lines.size - 1] = longer
            else lines += word
        }
        return lines
    }

    /** A text out of the game: row [row] of the picture [name], which has [size] numbers of four characters in a row. */
    private fun Pen.line(name: String, row: Int, size: Int): String {
        val letters = pictures.numbers(name) ?: return ""
        val text = StringBuilder()
        for (i in row * size until (row + 1) * size) {
            val four = letters.getOrNull(i)?.toRawBits() ?: return ""
            for (k in 0..3) {
                val letter = four shr k * 8 and 0xff
                if (letter == 0) return text.toString()
                text.append(letter.toChar())
            }
        }
        return text.toString()
    }

    /** A part of the sheet with the game's display, in its pixels. */
    private class Spot(val left: Int, val top: Int, val right: Int, val bottom: Int) {
        val width get() = right - left
        val height get() = bottom - top
    }

    private class Look(val spot: Spot, val color: Int, val low: Int)

    /** What the game's map marks, as GamePanels::AllianceMark has it, with the game's sign and colour for each. */
    private enum class Mark(val spot: Spot, val color: Int, val waits: Boolean) {
        Goal(Spot(240, 154, 269, 183), 0xfff24a45.toInt(), true),
        Person(Spot(298, 165, 309, 197), 0xffffff00.toInt(), true),
        Door(Spot(240, 183, 269, 212), 0xfff29e45.toInt(), false),
        Shield(Spot(269, 154, 298, 183), 0xff8f8fff.toInt(), false),
        Case(Spot(298, 139, 330, 165), 0xff8f8fff.toInt(), false),
    }

    /** The values of each of the heroes: GamePanels::AllianceHero. */
    private enum class Hero { LEVEL, HEALTH, ENERGY, TO_NEXT, PROGRESS, GAUGES, COLOUR }

    companion object {
        /** The parts of the pictures, in the order of ULTIMATE_ALLIANCE_TEXTURES in pcsx2/GamePanels/UltimateAlliance.cpp. */
        private const val MAP_PART = 2
        private const val GOALS_PART = 4
        private const val HEROES_PART = 8
        private val ALWAYS = setOf("letters", "capitals", "display")

        /** GamePanels::ALLIANCE_TEAM and what stands beside it. */
        private const val TEAM = 4
        private const val POWER_COUNT = 4
        private const val XTREME = 3
        private const val GOAL_COUNT = 8
        private val POWERS_AT = TEAM * Hero.entries.size
        private val GOALS_AT = POWERS_AT + POWER_COUNT
        private val MARKS_AT = GOALS_AT + GOAL_COUNT
        private val MARK_COUNT = GamePanelFrame.POINT_COUNT - MARKS_AT
        private const val PLACE_STEP = 4f
        private const val DOWN = 1 shl 16
        private const val THERE = 1
        private const val READY = 2
        private const val EXTRA = 0x10000
        private const val NAME = 8 // numbers of four characters each
        private const val LINE = 41

        /** The numbers of "mapat". */
        private const val WEST = 0
        private const val NORTH = 1
        private const val STEP = 2
        private const val ACROSS = 3
        private const val DOWNWARDS = 4

        /** How much of the level the near view has, and the least that the other one has, in the game's unit. */
        private const val NEAR = 1700f
        private const val LEAST_WIDE = 2300f

        private val LETTERS = letterSheet("letters")
        private val EDGES = letterSheet("edges")
        private fun letterSheet(name: String) = Sheet(name, String(CharArray(95) { ' ' + it }), 16, 20, 20, shaped = true, gap = -1, space = 6)
        private val CAPITALS = Sheet("capitals", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789,-./:", 16, 32, 48, shaped = true, gap = -3, space = 10)

        /** The game writes its small letters wider than they need to be. */
        private const val SQUEEZE = .84f
        private const val NARROWEST = .8f
        private const val LEADING = .92f

        private val COINS = Spot(466, 149, 511, 196)
        private val RING_SPOT = Spot(241, 1, 354, 113)
        private val SMALL_RING = Spot(355, 1, 427, 73)
        private val DARK_RING = Spot(429, 1, 501, 73)
        private val RED_BAR = Look(Spot(356, 76, 510, 86), 0xffff3d00.toInt(), 0xffff6a50.toInt())
        private val BLUE_BAR = Look(Spot(356, 90, 510, 100), 0xff2f9fe8.toInt(), 0xff70c8ff.toInt())

        /** The directional button of each place of the team: up, right, left and down. */
        private val TURNS = floatArrayOf(0f, 90f, 270f, 180f)

        /** The buttons of the powers. */
        private val BUTTONS = arrayOf(Spot(0, 0, 60, 60), Spot(60, 0, 120, 60), Spot(120, 0, 180, 60), Spot(180, 0, 240, 60))
        private val BUTTON_COLOURS = intArrayOf(0xff2f86bb.toInt(), 0xffb8455d.toInt(), 0xff9c57a4.toInt(), 0xff008f58.toInt())

        private const val LEAST = 32f // of a text in the letters of the app
        private const val EDGE = 16f
        private const val END = GamePanelFit.WIDTH - EDGE
        private const val GAP = 10f
        private const val PAD = 16f
        private const val HEAD = 72f
        private const val TITLE = 46f
        private const val TEXT = 40f
        private const val HINT = 34f
        private const val MAP_WIDE = 650f
        private const val GOALS = 172f
        private const val POWERS = 134f
        private const val RING = 170f
        private const val POINTS_WIDE = 82f
        private const val MARGIN = 26f
        private const val MARK = 46f

        private const val NIGHT = 0xff081220.toInt()
        private const val DEEP = 0xff12294a.toInt()
        private const val PANEL = 0xff1b2027.toInt()
        private const val BAND_DARK = 0xff0a2544.toInt()
        private const val BAND = 0xff15508f.toInt()
        private const val SKY = 0xff2a8fe6.toInt()
        private const val SKY_DARK = 0xff14569a.toInt()
        private const val FAINT_SKY = 0xff86c4f4.toInt()
        private const val STEEL = 0xff8b97a6.toInt()
        private const val STEEL_DARK = 0xff4a5563.toInt()
        private const val LIGHT = 0xfff4f6f9.toInt()
        private const val FAINT = 0xff98a2ae.toInt()
        private const val YELLOW = 0xffffd21a.toInt()
        private const val GOLD = 0xffe0a83a.toInt()
        private const val GREEN = 0xff35e04a.toInt()
        private const val LOW = 0xffff6a50.toInt()
        private const val SHADE = 0x90060b14.toInt()
        private const val SHADE_LED = 0x60060b14
        private const val SHADE_DOWN = 0xb0060b14.toInt()
        private const val RED_DOWN = 0xb0580606.toInt()
    }
}
