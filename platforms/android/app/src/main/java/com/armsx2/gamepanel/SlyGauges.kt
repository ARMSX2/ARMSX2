// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.i18n.I18n
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Sly 3, as a page of a comic: the area from above with the game's waypoints and what the job asks for, who is played with
 * health, gadget power and coins, and the gadgets on L1, L2 and R2 with what they cost.
 *
 * The page takes all the height there is. More of it makes the map and the portrait higher first, and then the gadgets.
 */
internal class SlyGauges : GameGauges() {
    /** The map and the numbers of its place, which come together. */
    override val ofScene: Int get() = MAP_PART

    override fun stays(name: String): Boolean = name != "map" && name != "place"

    /** The reader has the sign of the one who is played. */
    override val changing: Int get() = SIGN_PART

    override fun painted(v: GamePanelFrame): Int = v[Field.Thief] + 1

    private var zoom = 1

    /** Whether the player has zoomed already and knows how. */
    private var zoomed = false

    /** The panel with the map, as it was drawn last. */
    private var mapRight = MIDDLE
    private var mapBottom = 600f

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (v[Field.Scene] == 0 || x > mapRight || y > mapBottom) return false
        zoom = (zoom + 1) % ZOOMS.size
        zoomed = true
        return true
    }

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Money)

    override val bar = BarColours(NIGHT, SKY, ORANGE)

    /** The game's menus: dark blue with thin lines across. */
    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        var y = top + 40
        while (y < bottom) {
            line(left, y, right, y, LINE, 3f)
            y += 92f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val thief = Thief.entries[v[Field.Thief].coerceIn(Thief.entries.indices)]
        val high = bottom - top
        val slots = SLOTS.indices.any { Gadget(v, it).number != 0 }
        val foot = bottom - EDGE - if (slots) (high * .2f).coerceIn(160f, 206f) + GAP else 0f
        scene(v, thief, EDGE, top + EDGE, MIDDLE - GAP / 2, foot)
        person(v, thief, MIDDLE + GAP / 2, top + EDGE, WIDE - EDGE, foot)
        if (!slots) return
        val each = (WIDE - 2 * EDGE - 2 * GAP) / SLOTS.size
        val icon = min(bottom - EDGE - foot - GAP - 22, 140f)
        // The names all have one size, the one at which the longest fits.
        val names = SLOTS.indices.map { split(v.text(GADGETS + it * GADGET_SIZE, GADGET_SIZE)) }
        val size = if (high > 960) 44f else 40f
        val widest = names.flatten().maxOf { length(it, size) }
        val fit = size * min(1f, (each - icon - 42) / max(1f, widest))
        for (i in SLOTS.indices) (EDGE + i * (each + GAP)).let { gadget(v, i, thief, it, foot + GAP, it + each, bottom - EDGE, icon, names[i], fit) }
    }

    // ---- Lettering --------------------------------------------------------------------------------

    /**
     * Text on the baseline [y] in the game's own lettering for talks, or in the heavy one of its titles, smaller where it would
     * be wider than [width]. Returns how wide it is.
     */
    private fun Pen.say(
        s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
        title: Boolean = false, shadow: Boolean = false,
    ): Float {
        val sheet = if (title) TITLES else LETTERS
        val signs = String(CharArray(s.length) { sign(s[it]) })
        val pixels = pictures.width(sheet, signs)
        if (pixels <= 0 || signs.any { it != ' ' && it !in CHARACTERS }) {
            if (shadow) label(s, x + size * .06f, y + size * .06f, size, INK, align, bold = true, width = width)
            label(s, x, y, size, color, align, bold = true, width = width)
            return min(width, paint.measureText(s))
        }
        val k = min(size * if (title) TITLE_PIXEL else LETTER_PIXEL, width / pixels)
        val wide = pixels * k
        val left = when (align) {
            Paint.Align.LEFT -> x
            Paint.Align.RIGHT -> x - wide
            else -> x - wide / 2
        }
        val up = y - k * if (title) TITLE_BASE else LETTER_BASE
        val off = size * .06f
        if (shadow) pictures.text(canvas, sheet, signs, left + off, up + off, sheet.width * k, sheet.height * k, INK)
        pictures.text(canvas, sheet, signs, left, up, sheet.width * k, sheet.height * k, color)
        return wide
    }

    /** How wide a text is in the lettering for talks. */
    private fun Pen.length(s: String, size: Float): Float {
        val pixels = pictures.width(LETTERS, String(CharArray(s.length) { sign(s[it]) }))
        if (pixels > 0) return pixels * size * LETTER_PIXEL
        label("", 0f, 0f, size, bold = true)
        return paint.measureText(s)
    }

    // ---- The panels -------------------------------------------------------------------------------

    /** The outline of a panel of a comic: four straight sides, none of them quite level. */
    private fun Pen.outline(x: Float, y: Float, x2: Float, y2: Float, lean: Float) {
        path.rewind()
        path.moveTo(x, y + lean)
        path.lineTo(x2 - lean, y)
        path.lineTo(x2, y2 - lean)
        path.lineTo(x + lean, y2)
        path.close()
    }

    /** Draws [content] in a panel, and then its frame. */
    private inline fun Pen.panel(x: Float, y: Float, x2: Float, y2: Float, lean: Float, color: Int, frame: Int, content: Pen.() -> Unit) {
        outline(x + 7, y + 9, x2 + 7, y2 + 9, lean)
        fill(SHADE)
        canvas.drawPath(path, paint)
        canvas.save()
        outline(x, y, x2, y2, lean)
        canvas.clipPath(path)
        canvas.drawColor(color)
        content()
        canvas.restore()
        outline(x, y, x2, y2, lean)
        stroke(INK, 13f)
        canvas.drawPath(path, paint)
        stroke(frame, 5f)
        canvas.drawPath(path, paint)
    }

    /** A star of many points, like the ones behind a blow in a comic. */
    private fun Pen.burst(x: Float, y: Float, radius: Float, points: Int, depth: Float, color: Int) {
        path.rewind()
        for (i in 0 until 2 * points) {
            val a = PI * i / points - PI / 2
            val r = if (i % 2 == 0) radius else radius * depth
            val px = x + (cos(a) * r).toFloat()
            val py = y + (sin(a) * r).toFloat()
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    // ---- Where he is and what he has to do --------------------------------------------------------

    private fun Pen.scene(v: GamePanelFrame, thief: Thief, x: Float, y: Float, x2: Float, y2: Float) {
        val job = v.text(JOB, JOB_SIZE)
        val lines = List(min(v[Field.Goals], LINE_COUNT)) { v.text(LINES + it * LINE_SIZE, LINE_SIZE) }.filter { it.isNotBlank() }
        if (v[Field.Scene] == 0) {
            panel(x, y, x2, y2, 10f, PANEL, thief.color) { indoors(thief, job, lines, x, y, x2, y2) }
            return
        }
        mapRight = x2
        mapBottom = y2
        val caption = if (job.isEmpty() && lines.isEmpty()) 0f else CAPTION_HEAD + lines.size * CAPTION_LINE
        panel(x, y, x2, y2, 10f, SEA, thief.color) {
            map(v, thief, x, y, x2, y2 - caption * .75f, y2)
        }
        if (caption > 0) caption(job, lines, x + 24, y2 - caption - 20, x2 - 24)
        if (zoomed) return
        // On the frame, until the player has tried it.
        box(x + 24, y - 20, 264f, 46f, INK, 12f)
        box(x + 27, y - 17, 258f, 40f, thief.dark, 10f)
        label(I18n.get("secondScreen.gauges.tapZoom"), x + 156, y + 13, 27f, Pen.INK, Pen.CENTER, bold = true, width = 238f)
    }

    /** What the job asks for, or which jobs there are, in the box of a comic's narrator. */
    private fun Pen.caption(job: String, lines: List<String>, x: Float, y: Float, x2: Float) {
        val high = CAPTION_HEAD + lines.size * CAPTION_LINE
        outline(x + 6, y + 8, x2 + 6, y + high + 8, 5f)
        fill(SHADE)
        canvas.drawPath(path, paint)
        outline(x, y, x2, y + high, 5f)
        fill(PAPER)
        canvas.drawPath(path, paint)
        stroke(INK, 5f)
        canvas.drawPath(path, paint)
        say(job.ifEmpty { "Jobs" }, x + 22, y + 48, 42f, RUST, width = x2 - x - 44, title = true)
        lines.forEachIndexed { i, s ->
            val base = y + CAPTION_HEAD + i * CAPTION_LINE + 26
            if (job.isEmpty()) number(i, x + 40, base - 12, 19f) else burst(x + 40, base - 12, 18f, 5, .42f, RUST)
            say(s, x + 72, base, 38f, INK, width = x2 - x - 94)
        }
    }

    /** Which of the jobs in the caption a mark on the map is. */
    private fun Pen.number(i: Int, x: Float, y: Float, radius: Float) {
        disc(x, y, radius + 4, INK)
        disc(x, y, radius, BEAM)
        label("${i + 1}", x, y + radius * .62f, radius * 1.7f, INK, Pen.CENTER, bold = true)
    }

    /** Where there is no map, the job has all the room, under the sign of the one who does it. */
    private fun Pen.indoors(thief: Thief, job: String, lines: List<String>, x: Float, y: Float, x2: Float, y2: Float) {
        val cx = (x + x2) / 2
        val high = y2 - y
        val text = if (job.isEmpty()) 0f else 84f + lines.size * 62f
        val cy = y + (high - text) / 2
        val radius = min((high - text) * .43f, 250f)
        burst(cx, cy, radius * 1.32f, 16, .74f, thief.dark)
        sign(thief, cx, cy, radius * 1.5f)
        if (job.isEmpty()) return
        val base = y2 - text
        say(job, cx, base + 20, 60f, ORANGE, Pen.CENTER, x2 - x - 60, title = true, shadow = true)
        lines.forEachIndexed { i, s -> say(s, cx, base + 88 + i * 62, 48f, Pen.INK, Pen.CENTER, x2 - x - 60) }
    }

    /** The sign of the one who is played, as in his gauge in the game, or else a mask. */
    private fun Pen.sign(thief: Thief, x: Float, y: Float, size: Float) {
        if (picture(thief.sign, x - size / 2, y - size / 2, size, size)) return
        // A mask with two ears.
        path.rewind()
        for ((i, p) in MASK.withIndex()) {
            val px = x + p.first * size / 2
            val py = y + p.second * size / 2
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        fill(thief.color)
        canvas.drawPath(path, paint)
        for (side in EYES) {
            path.rewind()
            path.moveTo(x + side * size * .08f, y + size * .05f)
            path.lineTo(x + side * size * .33f, y - size * .06f)
            path.lineTo(x + side * size * .26f, y + size * .07f)
            path.close()
            fill(Pen.INK)
            canvas.drawPath(path, paint)
        }
    }

    // ---- The map ----------------------------------------------------------------------------------

    /** The map around the player, who is in the middle of what is above [y2]. It goes on behind the caption, down to [end]. */
    private fun Pen.map(v: GamePanelFrame, thief: Thief, x: Float, y: Float, x2: Float, y2: Float, end: Float) {
        val cx = (x + x2) / 2
        val cy = (y + y2) / 2
        val k = ZOOMS[zoom]
        val east = v[Field.East]
        val north = v[Field.North]
        val place = pictures.numbers("place")
        // A net behind the map, which is all there is until the map comes.
        var i = Math.floorDiv((east - (cx - x) / k).toInt(), NET.toInt()) + 1
        while (cx + (i * NET - east) * k < x2) (cx + (i++ * NET - east) * k).let { line(it, y, it, end, THREAD, 2f) }
        i = Math.floorDiv((north - (end - cy) / k).toInt(), NET.toInt()) + 1
        while (cy - (i * NET - north) * k > y) (cy - (i++ * NET - north) * k).let { line(x, it, x2, it, THREAD, 2f) }
        if (place != null && place.size >= 5) {
            val pixel = place[2] * k
            picture("map", cx + (place[0] - east) * k, cy - (place[1] - north) * k, place[3] * pixel, place[4] * pixel)
        }

        val marks = List(min(v[Field.Nearby], MARK_COUNT)) { Mark(v, it) }
        // The first ones go on top.
        var job = marks.count { it.kind == SlyMark.Job }
        for (mark in marks.asReversed()) {
            if (mark.kind == SlyMark.Job) job--
            var dx = (mark.east - east) * k
            var dy = (north - mark.north) * k
            // What is close to the player stands beside his sign, and not under it.
            val far = hypot(dx, dy)
            if (far < CLOSE) {
                dx = if (far < 1) 0f else dx * CLOSE / far
                dy = if (far < 1) -CLOSE else dy * CLOSE / far
            }
            // What is farther than the panel shows waits at its edge.
            val room = if (dy < 0) cy - y - HINT - RIM else y2 - cy - RIM
            val fit = min(1f, min(((x2 - x) / 2 - RIM) / max(1f, abs(dx)), room / max(1f, abs(dy))))
            mark(mark.kind, job, cx + dx * fit, cy + dy * fit, fit < 1, dx, dy)
        }
        player(thief, v[Field.Facing], cx, cy)
    }

    private fun Pen.mark(kind: SlyMark, job: Int, x: Float, y: Float, away: Boolean, dx: Float, dy: Float) {
        if (away) {
            // Which way it is.
            val far = max(1f, hypot(dx, dy))
            val ux = dx / far
            val uy = dy / far
            path.rewind()
            path.moveTo(x + ux * 52, y + uy * 52)
            path.lineTo(x + ux * 24 - uy * 26, y + uy * 24 + ux * 26)
            path.lineTo(x + ux * 24 + uy * 26, y + uy * 24 - ux * 26)
            path.close()
            stroke(INK, 8f)
            canvas.drawPath(path, paint)
            fill(if (kind == SlyMark.Safehouse) YELLOW else BEAM)
            canvas.drawPath(path, paint)
        }
        when (kind) {
            SlyMark.Job -> number(job, x, y, 27f)
            SlyMark.Goal -> {
                burst(x, y, 44f, 9, .7f, INK)
                burst(x, y, 36f, 9, .7f, BEAM)
                if (!picture("beacon", x - 21, y - 21, 42f, 42f)) disc(x, y, 11f, INK)
            }
            // The game's yellow arrow over the door.
            SlyMark.Safehouse -> for ((size, color) in ARROWS) {
                path.rewind()
                path.moveTo(x - 13 - size, y - 32 - size)
                path.lineTo(x + 13 + size, y - 32 - size)
                path.lineTo(x + 10 + size, y + 2 - size)
                path.lineTo(x + 25 + size * 1.6f, y + 2 - size)
                path.lineTo(x, y + 32 + size * 1.5f)
                path.lineTo(x - 25 - size * 1.6f, y + 2 - size)
                path.lineTo(x - 10 - size, y + 2 - size)
                path.close()
                fill(color)
                canvas.drawPath(path, paint)
            }
        }
    }

    /** The player: a point the way he faces, [facing] degrees clockwise from north, and his sign. */
    private fun Pen.player(thief: Thief, facing: Int, x: Float, y: Float) {
        canvas.save()
        canvas.rotate(facing.toFloat(), x, y)
        for ((size, color) in listOf(7f to INK, 0f to ORANGE)) {
            path.rewind()
            path.moveTo(x, y - 66 - size * 1.5f)
            path.lineTo(x - 27 - size, y - 20)
            path.lineTo(x + 27 + size, y - 20)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
        disc(x, y, 39f, INK)
        disc(x, y, 33f, ORANGE)
        disc(x, y, 28f, thief.pale)
        sign(thief, x, y, 52f)
    }

    // ---- Who is played ----------------------------------------------------------------------------

    private fun Pen.person(v: GamePanelFrame, thief: Thief, x: Float, y: Float, x2: Float, y2: Float) {
        val bars = y2 - 2 * BAR_ROOM - 6
        val cx = (x + x2) / 2
        val foot = bars - 16
        panel(x, y, x2, foot, 10f, PANEL, thief.color) {
            val size = min(foot - y - 62 - COINS, x2 - x - 20)
            val cy = foot - 58 - size * .5f
            val radius = size * .62f
            burst(cx, cy, radius * 1.5f, 18, .7f, thief.dark)
            disc(cx, cy, radius * .86f, thief.color)
            disc(cx, cy, radius * .78f, thief.pale)
            if (!picture(thief.picture, cx - size / 2, foot - 58 - size, size, size)) sign(thief, cx, cy, radius * 1.2f)
        }
        // The name, on a band across the foot of the panel.
        outline(x + 18, foot - 72, x2 - 18, foot + 4, 6f)
        fill(INK)
        canvas.drawPath(path, paint)
        stroke(thief.color, 4f)
        canvas.drawPath(path, paint)
        say(thief.title, cx, foot - 16, 54f, YELLOW, Pen.CENTER, x2 - x - 70, title = true)
        // The coins, where the game has them.
        say("${v[Field.Money]}", x2 - 84, y + 66, 56f, YELLOW, Pen.RIGHT, x2 - x - 130, title = true, shadow = true)
        if (!picture("coin", x2 - 78, y + 16, 60f, 60f)) {
            disc(x2 - 48, y + 46, 28f, INK)
            disc(x2 - 48, y + 46, 23f, YELLOW)
        }
        val hurt = v[Field.Health] * 4 <= v[Field.Capacity]
        bar("Health", v[Field.Health], v[Field.Capacity], x, bars, x2, if (hurt) RED else LIFE)
        bar("Gadget power", v[Field.Magic], v[Field.MagicCap], x, bars + BAR_ROOM, x2, POWER)
    }

    private fun Pen.bar(name: String, now: Int, most: Int, x: Float, y: Float, x2: Float, color: Int) {
        say(name, x + 4, y + 32, 34f, SKY)
        say("$now", x2 - 4, y + 32, 38f, Pen.INK, Pen.RIGHT)
        val from = y + 42
        val until = y + BAR_ROOM - 10
        outline(x, from, x2, until, 4f)
        fill(INK)
        canvas.drawPath(path, paint)
        if (now > 0 && most > 0) {
            val end = x + 8 + (x2 - x - 16) * min(1f, now.toFloat() / most)
            outline(x + 7, from + 7, max(end, x + 18), until - 7, 3f)
            fill(color)
            canvas.drawPath(path, paint)
            line(x + 16, from + 13, max(end - 10, x + 16), from + 13, GLOSS, 5f)
        }
    }

    // ---- The gadgets ------------------------------------------------------------------------------

    private fun Pen.gadget(
        v: GamePanelFrame, slot: Int, thief: Thief, x: Float, y: Float, x2: Float, y2: Float, icon: Float, name: List<String>, size: Float,
    ) {
        val gadget = Gadget(v, slot)
        val high = y2 - y
        val power = v[Field.Magic]
        val ready = gadget.number != 0 && power >= gadget.cost
        panel(x, y, x2, y2, 8f, PANEL, if (ready) thief.color else FAINT) {
            // An empty place has the sign of its owner, in the dark.
            if (gadget.number == 0) {
                sign(thief, (x + x2) / 2, (y + y2) / 2, high * .8f)
                canvas.drawColor(EMPTY)
            } else {
                burst(x + 16 + icon / 2, (y + y2) / 2, icon * .76f, 14, .74f, if (ready) thief.dark else SHADE)
            }
        }
        if (gadget.number != 0) {
            val iconX = x + 16
            val iconY = (y + y2 - icon) / 2
            if (!picture(gadget.picture, iconX, iconY, icon, icon)) burst(iconX + icon / 2, iconY + icon / 2, icon * .4f, 5, .45f, if (ready) YELLOW else FAINT)
            // One he cannot pay for lies in the dark.
            if (!ready) {
                canvas.save()
                outline(x + 6, y + 6, x2 - 6, y2 - 6, 8f)
                canvas.clipPath(path)
                box(x, y, icon + 24, high, VEIL, 0f)
                canvas.restore()
            }
        }
        // The button, as the game writes it.
        box(x + 8, y + 6, 74f, 50f, INK, 10f)
        box(x + 12, y + 10, 66f, 42f, BUTTON, 8f)
        label(SLOTS[slot], x + 45, y + 45, 36f, if (gadget.number != 0) SKY else FAINT, Pen.CENTER, bold = true)

        val left = x + icon + 28
        val room = x2 - left - 14
        if (gadget.number == 0) return
        val first = if (gadget.cost > 0) y + high * if (name.size > 1) .29f else .4f else (y + y2) / 2 + size * if (name.size > 1) -.2f else .33f
        name.forEachIndexed { i, s -> say(s, left, first + i * size * 1.05f, size, if (ready) Pen.INK else SKY, width = room) }
        val base = y2 - high * .13f
        when {
            gadget.cost == 0 -> return
            // It takes power for as long as he holds the button.
            gadget.held -> for (i in 0 until 4) bolt(left + 14 + i * 34, base - 17, 50f - i * 9, if (ready) POWER else RED)
            else -> {
                bolt(left + 14, base - 17, 50f, if (ready) POWER else RED)
                say("${gadget.cost}", left + 42, base, 52f, if (ready) POWER else RED, title = true)
                // How often he can use it with the power he has.
                say("x${power / gadget.cost}", x2 - 20, base, 40f, if (ready) SKY else RED, Pen.RIGHT)
            }
        }
    }

    private fun Pen.bolt(x: Float, y: Float, size: Float, color: Int) {
        path.rewind()
        for ((i, p) in BOLT.withIndex()) {
            if (i == 0) path.moveTo(x + p.first * size, y + p.second * size) else path.lineTo(x + p.first * size, y + p.second * size)
        }
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** The people the player can be: GamePanels::SlyThief, in its order. */
    internal enum class Thief(val title: String, val picture: String, val color: Int, val dark: Int, val pale: Int) {
        Sly("Sly Cooper", "sly", 0xff2f86d8.toInt(), 0xff0d3f7c.toInt(), 0xff8cc4ec.toInt()),
        Bentley("Bentley", "bentley", 0xff2ea35c.toInt(), 0xff0f4a34.toInt(), 0xff9ad9ab.toInt()),
        Murray("Murray", "murray", 0xffc0559f.toInt(), 0xff5a1b4c.toInt(), 0xffecb6d8.toInt()),
        Guru("The Guru", "guru", 0xffa9583a.toInt(), 0xff51241a.toInt(), 0xffe7b48c.toInt()),
        PandaKing("Panda King", "panda", 0xffc23a2c.toInt(), 0xff5b1614.toInt(), 0xfff0b08e.toInt()),
        ;

        val sign = "sign$ordinal"
    }

    /** What a waypoint stands for: GamePanels::SlyMark, in its order. */
    internal enum class SlyMark { Safehouse, Job, Goal }

    internal class Mark(v: GamePanelFrame, index: Int) {
        val east = v.pointX(2 * index)
        val north = v.pointY(2 * index)
        val kind = SlyMark.entries[v.values[Field.Points.ordinal + 2 * index + 1].coerceIn(SlyMark.entries.indices)]
    }

    /** What is on one of [SLOTS]. */
    internal class Gadget(v: GamePanelFrame, slot: Int) {
        private val bits = v.values[Field.GadgetL1.ordinal + slot]

        /** Its number in the game, or 0 for a button without one. */
        val number = bits and 0xff

        /** What it takes of the gadget power, at once or for as long as it is [held]. */
        val cost = bits ushr 8 and 0xff
        val held = bits ushr 16 != 0

        /** Both levels of the shadow power have the same picture. */
        val picture get() = "${if (number == 34) 32 else number}"
    }

    internal companion object {
        const val NIGHT = 0xff04204a.toInt()
        const val LINE = 0xff0d3263.toInt()
        const val PANEL = 0xff06285a.toInt()
        const val INK = 0xff050a18.toInt()
        const val SHADE = 0xa0030b1e.toInt()
        const val VEIL = 0xb0061c40.toInt()
        const val EMPTY = 0xd806285a.toInt()
        const val SEA = 0xff0b224a.toInt()
        const val THREAD = 0xff16386e.toInt()
        const val SKY = 0xff9fcdf5.toInt()
        const val FAINT = 0xff5877a3.toInt()
        const val BEAM = 0xff4fd8ff.toInt()
        const val YELLOW = 0xffffcf1f.toInt()
        const val ORANGE = 0xffff9a12.toInt()
        const val POWER = 0xffffa033.toInt()
        const val LIFE = 0xff4da6e8.toInt()
        const val RED = 0xffff5a48.toInt()
        const val RUST = 0xffb03a10.toInt()
        const val PAPER = 0xffffe28a.toInt()
        const val BUTTON = 0xff26303f.toInt()
        const val GLOSS = 0x66ffffff

        const val WIDE = GamePanelFit.WIDTH
        const val EDGE = 24f
        const val GAP = 24f

        /** Between the map and the portrait. */
        const val MIDDLE = 806f
        const val BAR_ROOM = 92f

        /** The height of the line with the coins. */
        const val COINS = 70f
        const val CAPTION_HEAD = 66f
        const val CAPTION_LINE = 48f

        /** How close a mark comes to the edge of the map. */
        const val RIM = 60f

        /** How close a mark comes to the player's. */
        const val CLOSE = 74f

        /** How far the line about the zoom reaches into the map. */
        const val HINT = 24f

        /** Units of the drawing to one of the game's, and the width of the net in the game's. */
        val ZOOMS = floatArrayOf(.16f, .085f, .042f)
        const val NET = 1000f

        /** The parts after the disc's, in the order of SLY_3_TEXTURES in pcsx2/GamePanels/Sly3.cpp. */
        const val MAP_PART = GamePanelNative.DISC_PART shl 1
        const val SIGN_PART = GamePanelNative.DISC_PART shl 3

        /**
         * The digits of a [Sheet] all take the room of the widest, which tears this lettering's numbers apart. Here they are
         * characters of no other use, so that each takes its own.
         */
        fun sign(c: Char): Char = if (c in '0'..'9') '\uE000' + (c - '0') else c

        val CHARACTERS = "!\"$%&'()+,-./0123456789:?ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz".map(::sign).joinToString("")
        val LETTERS = Sheet("letters", CHARACTERS, 13, 76, 76, shaped = true, gap = 4, space = 20)
        val TITLES = Sheet("titles", CHARACTERS, 13, 96, 76, shaped = true, gap = 3, space = 22)

        /** Where a letter's baseline is in its square, and the size of a pixel for text of the size 1. */
        const val LETTER_BASE = 60f
        const val TITLE_BASE = 62f
        const val LETTER_PIXEL = .0165f
        const val TITLE_PIXEL = .0132f

        val SLOTS = arrayOf("L1", "L2", "R2")
        val EYES = floatArrayOf(-1f, 1f)
        val ARROWS = arrayOf(7f to INK, 0f to YELLOW)
        val MASK = arrayOf(
            -1f to -.55f, -.5f to -.3f, 0f to -.2f, .5f to -.3f, 1f to -.55f, .82f to .1f, .4f to .42f, 0f to .55f, -.4f to .42f, -.82f to .1f,
        )
        val BOLT = arrayOf(.1f to -.5f, -.3f to .08f, -.02f to .08f, -.12f to .5f, .3f to -.1f, .02f to -.1f)

        /** How the reader fills [Field.Points]: SLY_JOB and the others in pcsx2/GamePanels/GamePanels.h. */
        const val MARK_COUNT = 6
        const val JOB = 12
        const val JOB_SIZE = 6
        const val LINES = 18
        const val LINE_SIZE = 9
        const val LINE_COUNT = 3
        const val GADGETS = 45
        const val GADGET_SIZE = 6

        /** A name of more than one word in two lines, as even as they can be. */
        fun split(name: String): List<String> {
            val gaps = name.indices.filter { name[it] == ' ' }
            if (gaps.isEmpty()) return listOf(name)
            val at = gaps.minBy { max(it, name.length - it - 1) }
            return listOf(name.take(at), name.drop(at + 1))
        }
    }
}
