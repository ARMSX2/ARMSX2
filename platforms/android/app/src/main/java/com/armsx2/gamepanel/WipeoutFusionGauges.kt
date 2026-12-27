// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Path
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * WipEout Fusion, in the glass and the lettering of the game's own display: the course from above with every ship on it, and beside
 * it place and lap, the weapon, the times, and the game's gauges for speed and shield.
 *
 * A tap on the course changes between all of it and the part ahead of the ship. More height goes to the course first.
 */
internal class WipeoutGauges : GameGauges() {
    /** The course with its place, and from the disc the pilot. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART or COURSE_PART

    override fun stays(name: String): Boolean = name !in SCENE

    /** The page shows the game's letters several times as large as the game does, so it makes larger ones of them. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for ((name, image) in textures) {
            val font = FONTS.firstOrNull { it.texture == name }
            if (font == null) put(name, image) else put(font.name, larger(image, font))
        }
    }

    /**
     * A font's picture [Font.scale] times as large. The game's large digits are of whole pixels, so each sign is blurred a little on
     * its own and then made sharp again, which leaves smooth edges in the same places. Only the shape counts, so it is white.
     */
    private fun larger(image: Bitmap, font: Font): Bitmap {
        val w = image.width
        val k = font.scale
        val pixels = IntArray(w * image.height)
        image.getPixels(pixels, 0, w, 0, 0, w, image.height)
        // How much each of the pixels around it counts, for each of the places within a pixel.
        val weights = Array(k) { i ->
            val at = (i + .5f) / k - .5f
            val row = FloatArray(2 * BLUR + 1) { exp(-(it - BLUR - at) * (it - BLUR - at) / (2 * SOFT * SOFT)) }
            val sum = row.sum()
            FloatArray(row.size) { row[it] / sum }
        }
        val made = IntArray(w * k * image.height * k)
        for (sign in font.signs.values) {
            val wide = sign.wide * k
            val high = min(font.high, image.height - sign.top)
            // First across and then down. Around the sign there is nothing.
            val across = FloatArray(wide * high)
            for (y in 0 until high) for (x in 0 until wide) {
                val row = weights[x % k]
                for (i in row.indices) {
                    val from = x / k + i - BLUR
                    if (from in 0 until sign.wide) across[y * wide + x] += row[i] * (pixels[(sign.top + y) * w + sign.left + from] ushr 24)
                }
            }
            for (y in 0 until high * k) for (x in 0 until wide) {
                val row = weights[y % k]
                var sum = 0f
                for (i in row.indices) {
                    val from = y / k + i - BLUR
                    if (from in 0 until high) sum += row[i] * across[from * wide + x]
                }
                val alpha = ((sum - 118) * k * .8f + 128).toInt().coerceIn(0, 255)
                made[(sign.top * k + y) * w * k + sign.left * k + x] = alpha shl 24 or 0xffffff
            }
        }
        return Bitmap.createBitmap(made, w * k, image.height * k, Bitmap.Config.ARGB_8888)
    }

    private var close = false

    /** Whether the player has changed the view already and knows how. */
    private var tapped = false

    /** All that the game's own display has. It goes as a whole, and only once its shapes are here. */
    override fun draws(pictures: Pictures): Set<Item> =
        if ("shapes" in pictures) setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Health, Item.Weapon) else emptySet()

    override val bar = BarColours(NIGHT, GLASS, YELLOW)

    /** The game's menus: nearly black, with thin lines and a broken ring. */
    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        var x = 40f
        while (x > left) x -= GRID
        while (x < right) {
            line(x, top, x, bottom, NET, 2f)
            x += GRID
        }
        var y = 40f
        while (y > top) y -= GRID
        while (y < bottom) {
            line(left, y, right, y, NET, 2f)
            y += GRID
        }
        for ((radius, from, until) in RINGS) {
            path.rewind()
            for (i in 0..40) {
                val a = Math.toRadians((from + (until - from) * i / 40).toDouble())
                val px = MAP_RIGHT / 2 + radius * cos(a).toFloat()
                val py = 400 + radius * sin(a).toFloat()
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            stroke(RING, 34f)
            paint.strokeCap = Paint.Cap.BUTT
            canvas.drawPath(path, paint)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val first = top + EDGE
        val last = bottom - EDGE
        course(v, EDGE, first, MAP_RIGHT, last)

        val x = MAP_RIGHT + GAP
        val x2 = WIDE - EDGE
        val head = grow(158f, 178f)
        val weapon = grow(134f, 156f)
        val gauges = grow(306f, 372f)
        val zone = v[Field.Event] == ZONE
        if (zone) {
            val middle = x + (x2 - x) * .34f
            capsule("level", "${v[Field.Level]}", "", x, first, middle - GAP / 2, first + head)
            capsule("score", "${v[Field.Score]}", "x${v[Field.Factor]}", middle + GAP / 2, first, x2, first + head)
        } else {
            val rank = RaceText.shows(v, RaceText.RANK)
            val laps = v[Field.Laps]
            val aim = v[Field.Aim]
            val destroy = aim == AIM_SHIPS
            // Where only a time counts, the game shows neither the place nor the laps.
            val timed = aim == AIM_LAP_TIME || aim == AIM_TIME
            val trial = v[Field.Event] == TRIAL
            val middle = if (rank || destroy) x + (x2 - x) * .62f else if (trial) x + (x2 - x) * .4f else x2 + GAP / 2
            if (rank) capsule("position", "${v[Field.Rank]}", "${v[Field.Cars]}", x, first, middle - GAP / 2, first + head)
            if (destroy) capsule("eliminations", "${v[Field.Eliminated]}", "${v[Field.AimCount]}", x, first, middle - GAP / 2, first + head)
            if (!timed) capsule(
                if (laps > 0) "laps" else "lap", if (v[Field.Lap] > 0) "${v[Field.Lap]}" else "", if (laps > 0) "$laps" else "",
                if (rank || destroy) middle + GAP / 2 else x, first, if (rank || destroy) x2 else middle - GAP / 2, first + head,
            )
            if (timed) target(v, x, first, x2, first + head) else if (trial) target(v, middle + GAP / 2, first, x2, first + head)
        }
        val second = first + head + GAP
        // There are no weapons in the zone, and the game counts the laps that are done.
        if (zone) capsule("laps", "${max(0, v[Field.Lap] - 1)}", "", x, second, x2, second + weapon) else weapon(v, x, second, x2, second + weapon)
        val third = second + weapon + GAP
        val foot = last - gauges
        when {
            zone -> level(v, x, third, x2, foot - GAP)
            v[Field.Lap] == 0 && v[Field.Aim] == 0 -> pilot(v, x, third, x2, foot - GAP)
            else -> times(v, x, third, x2, foot - GAP)
        }
        gauges(v, x, foot, x2, last)
    }

    // ---- Lettering --------------------------------------------------------------------------------

    /**
     * Text on the baseline [y] in the game's own letters, whose capitals would be [size] high, smaller where it would be wider than
     * [width]. [figures] takes the digits of the large numbers, and [steady] gives all of them the same room, for a running clock.
     */
    private fun Pen.say(
        s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
        figures: Boolean = false, steady: Boolean = false,
    ): Float {
        val font = if (figures) FIGURES else LETTERS
        if (font.name !in pictures || s.any { it != ' ' && it !in font.signs }) {
            val points = size * 1.38f
            label(s, x, y, points, color, align, bold = true, width = width)
            return min(width, paint.measureText(s))
        }
        val pixels = font.width(s, steady)
        val k = min(size / font.capital, width / max(1f, pixels))
        var at = when (align) {
            Paint.Align.LEFT -> x
            Paint.Align.RIGHT -> x - pixels * k
            else -> x - pixels * k / 2
        }
        for (ch in s) {
            val room = font.room(ch, steady)
            font.signs[ch]?.let {
                val shift = if (steady && ch.isDigit()) (room - font.gap - it.wide) / 2 * k else 0f
                val n = font.scale
                pictures.part(
                    canvas, font.name, it.left * n, it.top * n, (it.left + it.wide) * n, (it.top + font.high) * n,
                    at + shift, y - font.base * k, it.wide * k, font.high * k, color,
                )
            }
            at += room * k
        }
        return pixels * k
    }

    // ---- The glass --------------------------------------------------------------------------------

    /** A frame of the game's display: dark glass with a light edge. */
    private fun Pen.glass(x: Float, y: Float, x2: Float, y2: Float, fill: Int = PANE, edge: Int = EDGE_LINE, corner: Float = 34f) {
        box(x, y, x2 - x, y2 - y, fill, corner)
        stroke(edge, 4f)
        canvas.drawRoundRect(x + 2, y + 2, x2 - 2, y2 - 2, corner, corner, paint)
    }

    /** A large number with a small one, as the game shows place and lap. */
    private fun Pen.capsule(name: String, large: String, small: String, x: Float, y: Float, x2: Float, y2: Float) {
        glass(x, y, x2, y2)
        val high = y2 - y
        val from = x + 24
        val until = x2 - 22
        say(name, until, y + 37, 19f, GLASS, Paint.Align.RIGHT)
        val rest = if (small.isEmpty()) 0f else say(small, until, y2 - 26, high * .25f, GLASS, Paint.Align.RIGHT, (until - from) * .4f) + 12
        // The score of a long game has all of the width, above the small number.
        if (large.length > 5) {
            say(large, from, y + high * .61f, high * .28f, Pen.INK, width = until - from, figures = true)
            return
        }
        // A long name reaches over the number.
        say(large, from, y2 - 25, min(high - if (name.length > 10) 74 else 58, 102f), Pen.INK, width = until - from - rest, figures = true)
    }

    /** The time for the next medal. In a time trial it is the best one's when he has them all. */
    private fun Pen.target(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val best = v[Field.BestLap].takeIf { it >= 0 } ?: Int.MAX_VALUE
        val challenge = v[Field.Aim] != 0
        val (name, field, color) = if (challenge) medal(v) else MEDALS.firstOrNull { v[it.second] < best } ?: MEDALS.last()
        glass(x, y, x2, y2)
        say("next medal", x2 - 22, y + 37, 19f, GLASS, Paint.Align.RIGHT)
        val time = v[if (challenge) Field.AimCount else field]
        say(clock(time, 1), x + 24, y + (y2 - y) * .62f, (y2 - y) * .3f, color, width = x2 - x - 46, figures = true, steady = true)
        say(name, x2 - 22, y2 - 24, 24f, color, Paint.Align.RIGHT)
    }

    private fun medal(v: GamePanelFrame) = MEDALS[v[Field.Medal].coerceIn(MEDALS.indices)]

    /** What it takes to win a challenge, in the game's words, or null where the page has it elsewhere. */
    private fun aim(v: GamePanelFrame): String? {
        val count = v[Field.AimCount]
        return when (v[Field.Aim]) {
            AIM_PLACE, AIM_WIN -> "finish $count${listOf("st", "nd", "rd").getOrElse(count - 1) { "th" }}"
            AIM_SHIPS -> if (count == 1) "1 ship" else "$count ships"
            AIM_LAPS -> if (count == 1) "1 lap" else "$count laps"
            else -> null
        }
    }

    // ---- The course -------------------------------------------------------------------------------

    private fun Pen.course(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val foot = y2 - CAPTION
        glass(x, y, x2, y2, PANE_DEEP)
        onTap(x, y, x2 - x, y2 - y) {
            close = !close
            tapped = true
        }
        val place = pictures.numbers("place")
        canvas.save()
        canvas.clipRect(x + 6, y + 6, x2 - 6, foot)
        if (place == null || place.size < 5) ahead(v, null, x, y, x2, foot)
        else if (close) ahead(v, place, x, y, x2, foot)
        else whole(v, place, x, y, x2, foot)
        canvas.restore()

        line(x + 24, foot, x2 - 24, foot, EDGE_LINE, 3f)
        val scene = max(0, v[Field.Scene] - 1) % (COURSES.size * RUNS)
        val wide = say(COURSES[scene / RUNS], x + 28, y2 - 17, 24f, Pen.INK)
        say("course ${scene % RUNS % 3 + 1}", x + 48 + wide, y2 - 17, 24f, GLASS)
        if (tapped) return
        label(I18n.get("secondScreen.gauges.tapZoom"), x2 - 28, y2 - 17, 27f, GLASS, Paint.Align.RIGHT, width = 300f)
    }

    /** All of the course, north up. */
    private fun Pen.whole(v: GamePanelFrame, place: FloatArray, x: Float, y: Float, x2: Float, y2: Float) {
        val unit = place[2]
        val wide = place[3] * unit
        val high = place[4] * unit
        val k = min((x2 - x - 2 * RIM) / wide, (y2 - y - 2 * RIM) / high)
        val left = (x + x2 - wide * k) / 2
        val up = (y + y2 - high * k) / 2
        picture("course", left, up, wide * k, high * k)
        ships(v, 1f, 0f) { east, north -> left + (east / 10f - place[0]) * k to up + (place[1] - north / 10f) * k }
    }

    /** What is ahead of the ship, which stands low in the picture and points up. */
    private fun Pen.ahead(v: GamePanelFrame, place: FloatArray?, x: Float, y: Float, x2: Float, y2: Float) {
        val cx = (x + x2) / 2
        val cy = y + (y2 - y) * .74f
        val east = v[Field.East] / 10f
        val north = v[Field.North] / 10f
        val turn = Math.toRadians(v[Field.Facing].toDouble())
        val across = cos(turn).toFloat()
        val along = sin(turn).toFloat()
        if (place != null) {
            canvas.save()
            canvas.rotate(-v[Field.Facing].toFloat(), cx, cy)
            val pixel = place[2] * CLOSE
            picture("course", cx + (place[0] - east) * CLOSE, cy - (place[1] - north) * CLOSE, place[3] * pixel, place[4] * pixel)
            canvas.restore()
        }
        ships(v, 1.35f, -v[Field.Facing].toFloat()) { e, n ->
            val dx = (e / 10f - east) * CLOSE
            val dy = (n / 10f - north) * CLOSE
            cx + dx * across - dy * along to cy - (dx * along + dy * across)
        }
    }

    /** Every ship where [at] puts it: the one that leads has its number, and those behind the player are paler. */
    private inline fun Pen.ships(v: GamePanelFrame, k: Float, turned: Float, at: (Int, Int) -> Pair<Float, Float>) {
        val ships = List(min(v[Field.Nearby], SHIPS)) { Ship(v, it) }
        val own = ships.firstOrNull() ?: return
        for (ship in ships.drop(1).filterNot { it.out }.sortedByDescending { it.rank }) {
            val (x, y) = at(ship.east, ship.north)
            val front = ship.rank < own.rank
            val radius = (if (ship.rank == 1) 17f else 11f) * k
            disc(x, y, radius + 4, NIGHT)
            disc(x, y, radius, if (front) AHEAD else BEHIND)
            if (ship.rank == 1) say("1", x, y + 9 * k, 18 * k, NIGHT, Paint.Align.CENTER)
        }
        val (x, y) = at(own.east, own.north)
        stroke(NIGHT, 12f)
        canvas.drawCircle(x, y, 44 * k, paint)
        stroke(YELLOW, 5f)
        canvas.drawCircle(x, y, 44 * k, paint)
        canvas.save()
        canvas.rotate(v[Field.Facing] + turned, x, y)
        for ((size, color) in OWN) {
            path.rewind()
            path.moveTo(x, y - (33 + size * 1.6f) * k)
            path.lineTo(x + (21 + size) * k, y + (22 + size) * k)
            path.lineTo(x, y + (11 + size * .6f) * k)
            path.lineTo(x - (21 + size) * k, y + (22 + size) * k)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    // ---- The weapon -------------------------------------------------------------------------------

    private fun Pen.weapon(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val number = v[Field.Held] - 1
        val weapon = WEAPONS.getOrNull(number)
        val high = y2 - y
        if (weapon == null) {
            glass(x, y, x2, y2, PANE, FAINT)
            say("no weapon", (x + x2) / 2, (y + y2) / 2 + 13, 26f, FAINT, Paint.Align.CENTER)
            return
        }
        glass(x, y, x2, y2, weapon.kind.dark, weapon.kind.edge)
        val size = high - 26
        val drawn = icon(number, x + 22, y + 13, size, size)
        val from = if (drawn) x + size + 44 else x + 30
        val words = weapon.title.split(' ')
        val rounds = v[Field.Clip]
        val until = x2 - 22 - if (rounds > 0) say("$rounds", x2 - 22, y2 - 28, high - 62, Pen.INK, Paint.Align.RIGHT, figures = true) + 14 else 0f
        val middle = (y + y2) / 2
        val cap = min(34f, high * .24f)
        words.forEachIndexed { i, s ->
            say(s, from, middle + cap / 2 + (i - (words.size - 1) / 2f) * cap * 1.62f, cap, Pen.INK, width = until - from)
        }
    }

    /** The game's icon of a weapon, in the middle of a box. False when it has none, or the shapes are not there. */
    private fun Pen.icon(number: Int, x: Float, y: Float, w: Float, h: Float): Boolean {
        val icon = shapes(pictures)?.icons?.get(number) ?: return false
        val k = min(w / icon.wide, h / icon.high)
        canvas.save()
        canvas.translate(x + w / 2, y + h / 2)
        canvas.scale(k, k)
        fill(Pen.INK)
        for (piece in icon.pieces) canvas.drawPath(piece, paint)
        canvas.restore()
        return true
    }

    // ---- The times --------------------------------------------------------------------------------

    private fun Pen.times(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        glass(x, y, x2, y2)
        val high = y2 - y
        val from = x + 26
        val until = x2 - 24
        val large = min(high * .34f, 82f)
        val emblem = 92f
        val under = y + 24 + large
        say(clock(v[Field.LapTime], 1), from, under, large, Pen.INK, width = until - from - emblem - 14, figures = true, steady = true)
        val aim = aim(v)
        emblem(v, until - emblem, y + 18, emblem, min(emblem, large + if (aim != null) 2 else 14))
        val rows = ArrayList<Pair<String, Int>>()
        val laps = v[Field.Laps]
        val room = y2 - 14 - under
        val trial = v[Field.Event] == TRIAL
        if (trial || laps <= 1) {
            if (trial) rows += "record" to v[Field.LapRecord]
            rows += "best" to v[Field.BestLap]
            rows += "last" to v[Field.LastLap]
        } else {
            for (i in 0 until min(laps, LAP_TIMES)) rows += "lap ${i + 1}" to v.values[Field.Points.ordinal + LAPS_AT + i]
            // The game keeps no list of more laps, but it has the last one.
            val over = v[Field.Lap] - 1
            if (over > LAP_TIMES) rows += "lap $over" to v[Field.LastLap]
        }
        // As many as there is room for, with those that are done.
        val above = if (aim != null) 1 else 0
        val fit = max(1, (room / ROW).toInt() - above)
        if (!trial) while (rows.size > fit) if (rows.last().second < 0) rows.removeAt(rows.lastIndex) else rows.removeAt(0)
        val step = min(room / (rows.size + above), 54f)
        val cap = min(27f, step * .56f)
        val lowest = y2 - 14 - (room - step * (rows.size + above)) / 2 - step * .22f
        if (aim != null) {
            val (name, _, color) = medal(v)
            val base = lowest - step * rows.size
            say(name, from, base, cap * .9f, color)
            say(aim, until, base, cap, color, Paint.Align.RIGHT)
        }
        rows.forEachIndexed { i, (name, time) ->
            val base = lowest - step * (rows.lastIndex - i)
            val color = if (time < 0) FAINT else if (time == v[Field.BestLap] && name.startsWith("lap")) YELLOW else Pen.INK
            say(name, from, base, cap * .9f, GLASS)
            say(if (time < 0) "-:--.--" else clock(time, 2), until, base, cap, color, Paint.Align.RIGHT, steady = true)
        }
    }

    /** Before the start: who flies, and for whom. */
    private fun Pen.pilot(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        glass(x, y, x2, y2)
        val high = y2 - y
        val pilot = v[Field.Pilot].coerceIn(PILOTS.indices)
        // The faces have much room around them.
        val face = min(high - 12, 230f)
        val drawn = pictures.part(canvas, "face", 40, 14, 216, 190, x + 12, y2 - 6 - face, face, face)
        val from = if (drawn) x + face + 18 else x + 30
        val until = x2 - 22
        val names = PILOTS[pilot].split(' ')
        val cap = 25f
        val base = y2 - 30
        names.reversed().forEachIndexed { i, s -> say(s, until, base - i * cap * 1.7f, cap, Pen.INK, Paint.Align.RIGHT, until - from) }
        val room = base - names.size * cap * 1.7f - 8 - (y + 18)
        if (emblem(v, from, y + 18, until - from, room)) return
        say(TEAMS[pilot / 2], until, y + 18 + room * .7f, 30f, YELLOW, Paint.Align.RIGHT, until - from)
    }

    /** The emblem of the player's team at the right end of a box. */
    private fun Pen.emblem(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float): Boolean {
        val wide = if (v[Field.Pilot] / 2 in WIDE_EMBLEMS) 4f else 1f
        val k = min(w / wide, h)
        if (k < 20) return false
        return picture("emblem", x + w - k * wide, y + (h - k) / 2, k * wide, k)
    }

    /** What is left of the time for this level of the zone. */
    private fun Pen.level(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val left = v[Field.TimeLeft]
        val hurry = left < 300
        glass(x, y, x2, y2, if (hurry) ALARM else PANE, if (hurry) RED else EDGE_LINE)
        val cap = min((y2 - y) * .5f, 104f)
        say("time left", x + 26, y + 44, 23f, GLASS)
        val time = String.format(Locale.ROOT, "%d.%d", left / 100, left / 10 % 10)
        say(time, x2 - 26, (y + 50 + y2) / 2 + cap / 2, cap, Pen.INK, Paint.Align.RIGHT, x2 - x - 52, figures = true, steady = true)
    }

    // ---- Speed and shield -------------------------------------------------------------------------

    private fun Pen.gauges(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val part = v[Field.Health].toFloat() / max(1, v[Field.Capacity])
        val critical = part < CRITICAL
        val low = part < LOW
        glass(x, y, x2, y2, if (critical) ALARM else PANE, if (low) RED else EDGE_LINE)
        val color = shieldColor(part)
        val written = if (low) SHINING else Pen.INK
        val from = x + 24
        val until = x2 - 22
        val shapes = shapes(pictures)
        val speed = v[Field.Speed]
        val speedLines = (speed.toFloat() / max(1, v[Field.DialEnd]) * GAUGE).toInt().coerceIn(0, GAUGE)
        val shieldLines = (part * GAUGE).toInt().coerceIn(if (v[Field.Health] > 0) 2 else 0, GAUGE)
        val high = y2 - y
        val cap = ((high - 160f) / 2).coerceIn(70f, 96f)
        if (shapes == null) {
            // Two bars, where the game's shapes are not there.
            say("$speed", until, y + 26 + cap, cap, Pen.INK, Paint.Align.RIGHT, figures = true)
            bar(from, y + 40 + cap, until, 40f, speedLines / GAUGE.toFloat(), BLUE)
            say("${v[Field.Health]}", until, y2 - 78, cap, written, Paint.Align.RIGHT, figures = true)
            say(if (critical) "critical" else "shield", from, y2 - 80, 26f, if (low) SHINING else GLASS)
            bar(from, y2 - 64, until, 40f, part, color)
            return
        }
        val k = (until - from) / shapes.wide
        val up = y2 - 22 - shapes.high * k
        lines(shapes.speed, speedLines, from, up, k) { SPEED_TONES[min(SPEED_TONES.lastIndex, it * SPEED_TONES.size / GAUGE)] }
        lines(shapes.shield, shieldLines, from, up, k) { color }
        say("$speed", from + shapes.wide * k * .72f, y + 26 + cap, cap, Pen.INK, Paint.Align.RIGHT, figures = true)
        val base = y + 26 + 2 * cap + 18
        say("${v[Field.Health]}", from + shapes.wide * k * .58f, base, cap, written, Paint.Align.RIGHT, figures = true)
        val room = shapes.wide * k * .58f - 14 - "${v[Field.Health]}".length * cap * .77f
        say(if (critical) "critical" else "shield", from, base, 20f, if (low) SHINING else GLASS, width = room)
    }

    private fun Pen.bar(x: Float, y: Float, x2: Float, high: Float, part: Float, color: Int) {
        box(x, y, x2 - x, high, EMPTY, 10f)
        if (part > 0) box(x, y, max(12f, (x2 - x) * min(1f, part)), high, color, 10f)
    }

    /** One of the game's two bent gauges, [filled] lines of it in its colours and the rest as empty glass. */
    private inline fun Pen.lines(gauge: FloatArray, filled: Int, x: Float, y: Float, k: Float, color: (Int) -> Int) {
        val count = gauge.size / 4
        var from = 0
        while (from < count - 1) {
            val shade = if (from < filled) color(from) else EMPTY
            var until = from + 1
            while (until < count - 1 && until != filled && (until > filled || color(until) == shade)) until++
            across(gauge, from, until, x, y, k)
            fill(shade)
            canvas.drawPath(path, paint)
            from = until
        }
        across(gauge, 0, count - 1, x, y, k)
        stroke(EDGE_LINE, 4f)
        canvas.drawPath(path, paint)
    }

    /** The outline of a gauge between two of its lines: along one end of them, and back along the other. */
    private fun Pen.across(gauge: FloatArray, from: Int, until: Int, x: Float, y: Float, k: Float) {
        path.rewind()
        path.moveTo(x + gauge[4 * from] * k, y + gauge[4 * from + 1] * k)
        for (i in from + 1..until) path.lineTo(x + gauge[4 * i] * k, y + gauge[4 * i + 1] * k)
        for (i in until downTo from) path.lineTo(x + gauge[4 * i + 2] * k, y + gauge[4 * i + 3] * k)
        path.close()
    }

    // ---- The shapes of the game's display ---------------------------------------------------------

    private var shapeNumbers: FloatArray? = null
    private var shapeCache: Shapes? = null

    private fun shapes(pictures: Pictures): Shapes? {
        val numbers = pictures.numbers("shapes") ?: return null
        if (numbers !== shapeNumbers) {
            shapeNumbers = numbers
            shapeCache = Shapes.of(numbers)
        }
        return shapeCache
    }

    private class Icon(val pieces: List<Path>, val wide: Float, val high: Float)

    /** The two gauges, as the ends of their lines from the upper left corner of both, and the icons, each around its own middle. */
    private class Shapes(val speed: FloatArray, val shield: FloatArray, val wide: Float, val high: Float, val icons: Map<Int, Icon>) {
        companion object {
            private const val ROW = 4
            private const val FIRST_ICON = 2

            fun of(numbers: FloatArray): Shapes? {
                val rows = numbers.size / ROW
                val byShape = (0 until rows).groupBy { numbers[ROW * it].toInt() }
                fun x(row: Int) = numbers[ROW * row + 2]
                fun y(row: Int) = numbers[ROW * row + 3] * STRETCH
                val both = byShape[0].orEmpty() + byShape[1].orEmpty()
                if (byShape[0]?.size != 2 * GAUGE || byShape[1]?.size != 2 * GAUGE) return null
                val left = both.minOf(::x)
                val up = both.minOf(::y)
                fun gauge(shape: Int): FloatArray {
                    val points = byShape.getValue(shape)
                    return FloatArray(points.size * 2) { if (it % 2 == 0) x(points[it / 2]) - left else y(points[it / 2]) - up }
                }
                val icons = byShape.filterKeys { it >= FIRST_ICON }.mapValues { (_, points) ->
                    val from = points.minOf(::x)
                    val until = points.maxOf(::x)
                    val high = points.minOf(::y)
                    val low = points.maxOf(::y)
                    val pieces = points.groupBy { numbers[ROW * it + 1] }.values.map { piece ->
                        Path().apply {
                            piece.forEachIndexed { i, row ->
                                val px = x(row) - (from + until) / 2
                                val py = y(row) - (high + low) / 2
                                if (i == 0) moveTo(px, py) else lineTo(px, py)
                            }
                            close()
                        }
                    }
                    Icon(pieces, max(1f, until - from), max(1f, low - high))
                }.mapKeys { it.key - FIRST_ICON }
                return Shapes(gauge(0), gauge(1), both.maxOf(::x) - left, both.maxOf(::y) - up, icons)
            }
        }
    }

    // ---- Letters ----------------------------------------------------------------------------------

    private class Sign(val left: Int, val top: Int, val wide: Int)

    /** One of the game's alphabets, whose letters each have their own width. All in pixels: a capital is as high as [capital]. */
    private class Font(
        val texture: String, val scale: Int, val high: Int, val base: Int, val capital: Float, val gap: Int, private val space: Int, rows: List<Row>,
    ) {
        /** The larger ones that the page draws with. */
        val name = "large $texture"

        class Row(val top: Int, val signs: String, vararg val from: Int)

        val signs: Map<Char, Sign> = rows.flatMap { row ->
            row.signs.mapIndexed { i, ch -> ch to Sign(row.from[2 * i], row.top, row.from[2 * i + 1] - row.from[2 * i]) }
        }.toMap()
        private val digit = signs.filterKeys { it.isDigit() }.values.maxOf { it.wide }

        /** From the start of a letter to the start of the next. */
        fun room(ch: Char, steady: Boolean): Int = (if (steady && ch.isDigit()) digit else signs[ch]?.wide ?: space) + gap

        fun width(s: String, steady: Boolean): Float = (s.sumOf { room(it, steady) } - gap).toFloat()
    }

    private enum class Kind(val dark: Int, val edge: Int) {
        Help(0xe0123f16.toInt(), 0xff5fdc6c.toInt()),
        Attack(0xe05c0a10.toInt(), 0xffff5a56.toInt()),
        Trap(0xe0420810.toInt(), 0xffd64a4a.toInt()),
        Drain(0xe06a3a00.toInt(), 0xffffa62e.toInt()),
        Super(0xe0321562.toInt(), 0xffa884ff.toInt()),
        Other(0xe0304050.toInt(), 0xffe4eef8.toInt()),
    }

    private class Weapon(val title: String, val kind: Kind)

    private class Ship(v: GamePanelFrame, index: Int) {
        private val at = Field.Points.ordinal + index * SHIP_SIZE
        val east = v.values[at]
        val north = v.values[at + 1]
        val rank = v.values[at + 2] and 0xff
        val out = v.values[at + 2] and OUT != 0
    }

    private companion object {
        /** The part of the pictures with the course, as the reader has it first. */
        const val COURSE_PART = GamePanelNative.DISC_PART shl 1
        val SCENE = setOf("course", "place", "emblem", "face")

        /** How far the letters are blurred before they are made sharp, and how many pixels to each side count for it. */
        const val SOFT = .8f
        const val BLUR = 3

        const val WIDE = GamePanelFit.WIDTH.toFloat()
        const val EDGE = 18f
        const val GAP = 12f
        const val MAP_RIGHT = 836f
        const val CAPTION = 60f
        const val RIM = 30f
        const val GRID = 80f

        /** Units of the page to one of the game's in the near view. */
        const val CLOSE = .8f

        // As in GamePanels.h.
        const val TRIAL = 2
        const val ZONE = 9
        const val SHIPS = 16
        const val SHIP_SIZE = 3
        const val OUT = 1 shl 16
        const val LAPS_AT = 48
        const val LAP_TIMES = 3
        const val AIM_PLACE = 1
        const val AIM_LAP_TIME = 2
        const val AIM_SHIPS = 3
        const val AIM_WIN = 4
        const val AIM_LAPS = 5
        const val AIM_TIME = 6

        /** The least height of a lap time. */
        const val ROW = 40f

        const val GAUGE = 101

        /** The display's pixels are higher than wide. */
        const val STRETCH = 1.714f

        /** The game writes that the shield is critical below a tenth of it, and its colour is nearly red below a quarter. */
        const val CRITICAL = .1f
        const val LOW = .25f

        const val NIGHT = 0xff040716.toInt()
        const val NET = 0xff0d1530.toInt()
        const val RING = 0xff0c1734.toInt()
        const val PANE = 0xd0152740.toInt()
        const val PANE_DEEP = 0xb0081226.toInt()
        const val ALARM = 0xf07a0c12.toInt()
        const val EDGE_LINE = 0xff6f8dab.toInt()
        const val GLASS = 0xffacbfd1.toInt()
        const val FAINT = 0xff44586f.toInt()
        const val EMPTY = 0x40dce8f4
        const val YELLOW = 0xfff4ea1e.toInt()
        const val RED = 0xffff3b30.toInt()
        const val SHINING = 0xffff8a80.toInt()
        const val BLUE = 0xff2a94ff.toInt()
        const val AHEAD = 0xffff6a3a.toInt()
        const val BEHIND = 0xffa9bccf.toInt()
        val OWN = listOf(7f to NIGHT, 0f to YELLOW)
        val RINGS = listOf(Triple(330f, 200f, 335f), Triple(330f, 20f, 150f), Triple(250f, 100f, 240f), Triple(250f, 280f, 420f))

        /** The colours of the speed from the start of its gauge to the end, as the game has them. */
        val SPEED_TONES = intArrayOf(
            0xffdfefff.toInt(), 0xffbfdfff.toInt(), 0xff9ecfff.toInt(), 0xff80bfff.toInt(), 0xff60afff.toInt(), 0xff60afff.toInt(),
            0xff3f9eff.toInt(), 0xff3f9eff.toInt(), 0xff1f8eff.toInt(), 0xff1f8eff.toInt(), 0xff007eff.toInt(), 0xff007eff.toInt(),
            0xff007eff.toInt(), 0xff0070e2.toInt(), 0xff0070e2.toInt(),
        )

        /** The colour of the shield at these parts of it, with an even change between them, as in the game. */
        private val SHIELD = listOf(.1f to 0xff1a10, .35f to 0xbf4699, .65f to 0x808cd9, .9f to 0x70bdf5)

        fun shieldColor(part: Float): Int {
            val next = SHIELD.indexOfFirst { part < it.first }
            if (next == 0) return SHIELD.first().second or (255 shl 24)
            if (next < 0) return SHIELD.last().second or (255 shl 24)
            val (from, a) = SHIELD[next - 1]
            val (until, b) = SHIELD[next]
            val k = (part - from) / (until - from)
            return listOf(16, 8, 0).fold(255) { c, bit ->
                val one = a shr bit and 255
                c shl 8 or (one + ((b shr bit and 255) - one) * k).toInt()
            }
        }

        private val MEDALS = listOf(
            Triple("bronze", Field.BronzeTime, 0xffd98a4a.toInt()), Triple("silver", Field.SilverTime, 0xffd3dde8.toInt()),
            Triple("gold", Field.GoldTime, 0xffffcf3a.toInt()),
        )

        val COURSES = listOf("florion height", "mandrashee", "cubiss float", "alca vexus", "vohl square", "temtesh bay", "katmoda 12", "devilia")

        /** Three courses in each place, and each of them in both directions. */
        const val RUNS = 6

        val TEAMS = listOf("feisar", "van-uber", "g-tech", "auricom", "eg-r", "tigron", "xios", "piranha")
        val WIDE_EMBLEMS = setOf(4, 6)
        val PILOTS = listOf(
            "daniel johnson", "carlos beneto", "songen grey", "nami mishima", "roberto sergio", "naomi turner", "pascale rouser", "franco gonzalez",
            "paul cheung", "alex reece", "omarr khumala", "sveta kirovski", "natasha belmondo", "zala wollf", "myima tsarong", "jann shlaudecker",
        )
        val WEAPONS = listOf(
            Weapon("turbo", Kind.Help), Weapon("autopilot", Kind.Help), Weapon("rockets", Kind.Attack), Weapon("mines", Kind.Trap),
            Weapon("missile", Kind.Attack), Weapon("quake", Kind.Trap), Weapon("gravity bomb", Kind.Trap), Weapon("super missiles", Kind.Super),
            Weapon("orbital laser", Kind.Super), Weapon("power swarm", Kind.Super), Weapon("shield drain", Kind.Super),
            Weapon("nitro rocket", Kind.Super), Weapon("penetrator", Kind.Super), Weapon("flame thrower", Kind.Attack),
            Weapon("plasma bolt", Kind.Trap), Weapon("seismic field", Kind.Super), Weapon("grenades", Kind.Attack), Weapon("bio snare", Kind.Super),
            Weapon("grav stinger", Kind.Trap), Weapon("proton cannon", Kind.Attack), Weapon("shield raider", Kind.Other),
            Weapon("hunter missile", Kind.Drain), Weapon("turbo enforcer", Kind.Drain), Weapon("stealth", Kind.Drain),
            Weapon("global drain", Kind.Drain), Weapon("shield", Kind.Help), Weapon("control jammer", Kind.Drain),
        )

        /** The large numbers of the game's display. */
        val FIGURES = Font(
            "digits", 4, 32, 31, 30f, 3, 12,
            listOf(
                Font.Row(0, ".012345", 0, 4, 5, 26, 27, 35, 36, 57, 58, 79, 80, 101, 102, 123),
                Font.Row(32, "6789:", 0, 21, 22, 43, 44, 65, 66, 87, 88, 92),
            ),
        )

        /** The letters of the game's menus, which has no capitals. */
        val LETTERS = Font(
            "letters", 3, 34, 28, 21f, 2, 9,
            listOf(
                Font.Row(
                    0, "!%',-./01234:", 1, 4, 54, 84, 106, 109, 136, 139, 140, 154, 155, 158, 159, 174, 175, 190, 191, 197, 198, 213, 214, 228,
                    229, 244, 245, 248,
                ),
                Font.Row(34, "56789abcdei", 1, 16, 17, 32, 33, 47, 48, 63, 64, 79, 170, 185, 186, 201, 202, 217, 218, 233, 234, 249, 250, 253),
                Font.Row(
                    68, "fghjklmnopqrstuv", 1, 16, 17, 32, 33, 48, 49, 55, 56, 71, 72, 78, 79, 104, 105, 120, 121, 136, 137, 152, 153, 168, 169, 183,
                    184, 199, 200, 215, 216, 231, 232, 247,
                ),
                Font.Row(102, "wxyz", 1, 26, 27, 42, 43, 58, 59, 74),
            ),
        )

        val FONTS = listOf(FIGURES, LETTERS)

        /** Minutes, seconds and [places] figures after the point, cut off and not rounded, as in the game. */
        fun clock(ms: Int, places: Int): String {
            val part = if (places == 1) ms / 100 % 10 else ms / 10 % 100
            return String.format(Locale.ROOT, "%d:%02d.%0${places}d", ms / 60000, ms / 1000 % 60, part)
        }
    }
}
