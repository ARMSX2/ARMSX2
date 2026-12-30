// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.PI
import kotlin.math.acos
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Jak II and Jak 3 (the [third]): the map of the city, the desert or the level, with the marks that the game has on its
 * own maps and the open missions; beside it his health, the eco, the four guns with what is left in each, gems and orbs.
 */
internal class JakGauges(private val third: Boolean) : GameGauges() {
    /** How much of the map shows: first the streets around him, after a tap what is close by, and then all of it. */
    private enum class Zoom { Around, Close, Whole }

    private var zoom = Zoom.Around
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        return false
    }

    private val look = if (third) SAND else STEEL

    /** What the player has seen of a level of Jak II is the first of the game's pictures in memory. */
    override val changing get() = if (third) 0 else GamePanelNative.DISC_PART shl 1

    /** The city is there as a whole, and the game has no such picture of it. */
    override fun painted(v: GamePanelFrame): Int = if (third || JakFrame(v).scene > CITY_2) 0 else JakFrame(v).unexplored + 1

    override val ofScene get() = GamePanelNative.DISC_PART or changing

    override fun stays(name: String): Boolean = name == "marks" || name.startsWith("gun") || name.endsWith("head")

    /** A level of Jak II is a plate and the map to lay over it, which shows only where he has been. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val map = textures["ground"] ?: return textures
        return textures - "ground" - "seen" + ("level" to uncovered(map, textures["seen"]))
    }

    private fun uncovered(map: Bitmap, seen: Bitmap?): Bitmap {
        val w = map.width
        val pixels = IntArray(w * map.height)
        // Nothing of it as long as his way is not known.
        if (seen != null) {
            map.getPixels(pixels, 0, w, 0, 0, w, map.height)
            val known = IntArray(seen.width * seen.height)
            seen.getPixels(known, 0, seen.width, 0, 0, seen.width, seen.height)
            cover(pixels, w, known, seen.width)
        }
        return Bitmap.createBitmap(pixels, w, map.height, Bitmap.Config.ARGB_8888)
    }

    /** Takes away what he has not seen. The map is finer than what the game keeps of his way. */
    fun cover(map: IntArray, width: Int, known: IntArray, knownWidth: Int) {
        val step = width / knownWidth
        for (i in map.indices) if (known[i / width / step * knownWidth + i % width / step] == 0) map[i] = 0
    }

    override val bar = BarColours(look.ground, INK, look.accent)

    /** Where there is no map on the page the game keeps its own. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Magic, Item.Weapon, Item.Ammunition, Item.Money) + if (pictures.hasStreets) setOf(Item.Map) else emptySet()

    override fun Pen.ground() {
        canvas.drawColor(look.ground)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = JakFrame(v)
        val above = top + EDGE
        val below = bottom - EDGE
        map(v, above, below)
        if (panel.scene != 0) onTap(left, top, MAP_RIGHT - left, bottom - top, holds = false) {
            zoom = Zoom.entries[(zoom.ordinal + 1) % Zoom.entries.size]
        }

        // The guns share the height that the others need not have, and what those leave goes to health and eco, then to the counts.
        val guns = KINDS.filter { panel.guns ushr it.first and 7 != 0 }
        val room = below - above - COUNTS - GAP
        val least = LEAST + powers(v).size * WORDS
        val each = if (guns.isEmpty()) 0f else min((room - least) / guns.size - GAP, 190f)
        val from = above + vital(v, above, room - guns.size * (each + GAP)) + GAP
        guns.forEachIndexed { i, kind -> gun(v, kind, from + i * (each + GAP), each) }
        val rest = from + guns.size * (each + GAP)
        counts(v, rest, below - rest)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, above: Float, below: Float) {
        val panel = JakFrame(v)
        val wanted = panel.wanted != 0
        val h = below - above - missions(v, below, if (below - above > 900f) 3 else 2)
        box(MAP_LEFT, above, MAP_RIGHT - MAP_LEFT, h, if (wanted) ALARM else look.rim, 18f)
        val x = MAP_LEFT + RIM
        val y = above + RIM
        val w = MAP_RIGHT - MAP_LEFT - 2 * RIM
        canvas.save()
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + h - 2 * RIM)
        path.lineTo(x, y + h - 2 * RIM)
        path.close()
        canvas.clipPath(path)
        canvas.drawColor(look.sea)
        if (panel.scene == 0) label("NO MAP OF THIS AREA", x + w / 2, y + h / 2, 36f, INK, CENTER, bold = true)
        else place(v, x, y, w, h - 2 * RIM)
        if (wanted) {
            box(x + w / 2 - 120f, y - 20f, 240f, 76f, ALARM, 18f)
            label("WANTED", x + w / 2, y + 41f, 42f, INK, CENTER, bold = true)
        }
        vehicle(v, x + 14f, y + 14f)
        canvas.restore()
    }

    private fun Pen.place(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = JakFrame(v)
        val size = size(panel.scene - 1)
        val whole = min(w / size.width, h / size.height)
        val k = max(whole, when (zoom) { Zoom.Around -> size.around; Zoom.Close -> size.close; Zoom.Whole -> 0f })
        val east = panel.east / 100f
        val north = panel.north / 100f
        // What is around him turns as on the game's small map, with him in the middle. All of the map stands still, and he moves on it.
        val near = k > whole
        val view = if (near) MapView(x + w / 2, y + h / 2, east, north, k, turn.degrees)
        else MapView(x + w / 2, y + h / 2, 0f, 0f, k, 0f)
        rotated(view.turn, view.x, view.y) {
            for (name in listOf("map", "level")) {
                picture(name, view.x - (view.east + size.width / 2f) * k, view.y + (view.north - size.height / 2f) * k, size.width * k, size.height * k)
            }
        }

        if (near) northAtEdge(view, w, h)

        val marks = List(panel.nearby) { JakMark(v, it) }
        val playerX = view.across(east, north)
        val playerY = view.down(east, north)
        val reach = panel.radar * k / 100
        if (marks.any { it.beyond }) {
            stroke(look.rim and 0x90ffffff.toInt(), 4f)
            canvas.drawCircle(playerX, playerY, reach, paint)
        }
        for (mark in marks) if (mark.cone) cone(view.across(mark.x, -mark.y), view.down(mark.x, -mark.y), mark, mark.facing + view.turn, k, playerX, playerY, reach)
        // What waits for him is drawn last, over the others.
        for (mark in marks.asReversed()) mark(mark, view.across(mark.x, -mark.y), view.down(mark.x, -mark.y), x, y, w, h)
        arrow(playerX.coerceIn(x + 36f, x + w - 36f), playerY.coerceIn(y + 36f, y + h - 36f), panel.facing + view.turn)
    }

    /** What a guard sees, who looks to [facing]. Like on the small map it gets weaker with the distance, and ends where that does: [reach] around the player. */
    private fun Pen.cone(x: Float, y: Float, mark: JakMark, facing: Float, k: Float, playerX: Float, playerY: Float, reach: Float) = rotated(facing, x, y) {
        // Where the guard is, from the player: to the guard's right and back.
        val turned = Math.toRadians(facing.toDouble())
        val fromX = ((x - playerX) * cos(turned) + (y - playerY) * sin(turned)).toFloat()
        val fromY = ((y - playerY) * cos(turned) - (x - playerX) * sin(turned)).toFloat()
        fill(mark.color and 0xffffff or 0x40000000)
        for (part in 1..4) {
            path.rewind()
            path.moveTo(x, y)
            for (i in -4..4) {
                val angle = i * 11.25f * PI.toFloat() / 180
                val dx = sin(angle)
                val dy = -cos(angle)
                val along = fromX * dx + fromY * dy
                val rim = sqrt(max(0f, along * along - fromX * fromX - fromY * fromY + reach * reach)) - along
                val far = min(mark.length * k * part / 4, max(0f, rim))
                path.lineTo(x + far * dx, y + far * dy)
            }
            path.close()
            canvas.drawPath(path, paint)
        }
    }

    /** One of the game's signs. The plain ones are discs: a small one, and several sizes in the last row but one. */
    private fun Pen.mark(mark: JakMark, x: Float, y: Float, left: Float, up: Float, w: Float, h: Float) {
        val small = mark.cone || mark.sign == DOT
        val plain = small || mark.sign in DISCS..DISCS + 5
        val radius = if (small) 11f else 9f + 2.5f * (mark.sign - DISCS)
        val half = if (plain) radius + 5f else 34f
        // One that the frame would cut stands beside it instead, whole and with a pointer.
        val outside = x < left + half || x > left + w - half || y < up + half || y > up + h - half
        val margin = half + 24f
        val px = if (outside) x.coerceIn(left + margin, left + w - margin) else x
        val py = if (outside) y.coerceIn(up + margin, up + h - margin) else y
        if (plain) {
            val color = vivid(mark.color)
            disc(px, py, radius + 4f, BLACK)
            disc(px, py, radius, color)
            if (outside) pointer(px, py, x - px, y - py, radius + 9f, color)
            return
        }
        val side = 64f
        if (!pictures.icon(canvas, mark.sign, SIGNS, px - side / 2, py - side / 2, side)) {
            disc(px, py, 19f, BLACK)
            disc(px, py, 14f, look.accent)
        }
        if (outside) pointer(px, py, x - px, y - py, 36f, INK)
    }

    /** The same shade as bright as it can be: the game's dots are dark, and small on this map. What has no shade stays grey. */
    private fun vivid(color: Int): Int {
        val parts = listOf(color shr 16 and 255, color shr 8 and 255, color and 255)
        val most = parts.max()
        if (most - parts.min() < 24) return PLAIN
        return parts.fold(255) { all, part -> all shl 8 or part * 255 / most }
    }

    /** A small triangle beside a mark at the edge of the map, towards what it stands for. */
    private fun Pen.pointer(x: Float, y: Float, dx: Float, dy: Float, from: Float, color: Int) {
        val length = hypot(dx, dy)
        val ax = dx / length
        val ay = dy / length
        path.rewind()
        path.moveTo(x + ax * (from + 16f), y + ay * (from + 16f))
        path.lineTo(x + ax * from - ay * 13f, y + ay * from + ax * 13f)
        path.lineTo(x + ax * from + ay * 13f, y + ay * from - ax * 13f)
        path.close()
        stroke(BLACK, 6f)
        canvas.drawPath(path, paint)
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) = rotated(degrees, x, y) {
        path.rewind()
        path.moveTo(x, y - 32f)
        path.lineTo(x + 23f, y + 25f)
        path.lineTo(x, y + 12f)
        path.lineTo(x - 23f, y + 25f)
        path.close()
        stroke(BLACK, 10f)
        canvas.drawPath(path, paint)
        fill(ARROW)
        canvas.drawPath(path, paint)
    }

    /**
     * The missions that he can do now, as the game's own list has them, below the map, and at the right what a tap does.
     * Returns how much height that takes.
     */
    private fun Pen.missions(v: GamePanelFrame, below: Float, most: Int): Float {
        val all = JakFrame(v).missions.split('\n').filter { it.isNotEmpty() }
        val lines = all.take(most)
        val h = max(lines.size, 1) * 46f + 6f
        var right = MAP_RIGHT - 6f
        if (JakFrame(v).scene != 0) {
            label(I18n.get("secondScreen.gauges.tapZoom"), right, below - 10f, 26f, look.dim, RIGHT, bold = true, width = 230f)
            right -= 250f
        }
        lines.forEachIndexed { i, line ->
            val y = below - h + 42f + i * 46f
            val more = if (i == lines.lastIndex && all.size > most) "  +${all.size - most}" else ""
            disc(MAP_LEFT + 16f, y - 12f, 8f, look.accent)
            label(line + more, MAP_LEFT + 38f, y, 36f, INK, bold = true, width = (if (i == lines.lastIndex) right else MAP_RIGHT) - MAP_LEFT - 38f)
        }
        return h
    }

    /** The bar and the turbos of the vehicle, which the game shows with some of them only. */
    private fun Pen.vehicle(v: GamePanelFrame, x: Float, y: Float) {
        val panel = JakFrame(v)
        val left = panel.condition
        val turbos = panel.boost
        if (left < 0 && turbos < 0) return
        val h = (if (left >= 0) 72f else 0f) + (if (turbos >= 0) 52f else 0f) + 12f
        box(x, y, 256f, h, SHADE, 14f)
        var at = y
        if (left >= 0) {
            label("VEHICLE", x + 16f, at + 38f, 28f, INK, bold = true)
            label("$left%", x + 240f, at + 38f, 34f, if (left <= 25) RED else INK, RIGHT, bold = true, width = 90f)
            meter(x + 16f, at + 52f, 224f, 18f, left, 100, if (left <= 25) RED else GREEN)
            at += 72f
        }
        if (turbos >= 0) {
            val ready = panel.charging == 0
            label("TURBO", x + 16f, at + 42f, 28f, if (ready) INK else look.dim, bold = true)
            for (i in 0..2) disc(x + 142f + i * 42f, at + 32f, 14f, if (i >= turbos) look.off else if (ready) look.accent else look.dim)
        }
    }

    // ---- Health and eco ----

    /** What he has learnt to do with eco, a line for each kind of it. */
    private fun powers(v: GamePanelFrame) =
        listOf((if (third) DARK_3 else DARK_2) to true, (if (third) LIGHT_3 else emptyList()) to false)
            .map { (all, dark) -> all.filter { JakFrame(v).powers ushr it.bit and 1 != 0 } to dark }.filter { it.first.isNotEmpty() }

    /** Health and eco, in this much height at most: beside each other, or with a larger ring above. Returns how high it is. */
    private fun Pen.vital(v: GamePanelFrame, y: Float, room: Float): Float {
        val panel = JakFrame(v)
        val lines = powers(v)
        val words = lines.size * WORDS
        val eco = if (third) 2 else 1
        val r = min((room - 50f - eco * 74f - words) / 2, 165f)
        val dark = panel.changed and 1 != 0
        val light = panel.changed and 2 != 0
        val h: Float
        if (r >= 100f) {
            h = 2 * r + 50f + eco * 74f + words
            box(SIDE, y, SIDE_WIDTH, h, look.panel, 18f)
            ring(v, SIDE + SIDE_WIDTH / 2, y + 20f + r, r)
            val x = SIDE + 24f
            ecoLine(if (third) "DARK" else "DARK ECO", panel.darkEco, x, y + 2 * r + 72f, 34f, DARK, dark)
            if (third) ecoLine("LIGHT", panel.lightEco, x, y + 2 * r + 146f, 34f, LIGHT, light)
        } else {
            h = room
            box(SIDE, y, SIDE_WIDTH, h, look.panel, 18f)
            val up = y + (h - LEAST - words) / 2
            ring(v, SIDE + 104f, up + 106f, 86f)
            if (third) {
                ecoLine("DARK", panel.darkEco, NUMBERS, up + 78f, 26f, DARK, dark)
                ecoLine("LIGHT", panel.lightEco, NUMBERS, up + 160f, 26f, LIGHT, light)
            } else {
                percent("DARK ECO", panel.darkEco, up + 34f, 98f, DARK, dark)
                meter(NUMBERS, up + 148f, SIDE + SIDE_WIDTH - 20f - NUMBERS, 24f, panel.darkEco, 100, DARK)
            }
        }
        lines.forEachIndexed { i, (known, isDark) ->
            words(known, if (isDark) panel.darkEco else panel.lightEco, y + h - 24f - (lines.lastIndex - i) * WORDS, if (isDark) DARK else LIGHT)
        }
        return h
    }

    /** His health around his face, or in Jak 3 around the two halves of the eco. */
    private fun Pen.ring(v: GamePanelFrame, x: Float, y: Float, r: Float) {
        val panel = JakFrame(v)
        val most = panel.capacity.coerceIn(1, 16)
        val health = panel.health
        val color = if (health * 4 <= most) RED else GREEN
        for (i in 0 until most) segment(x, y, r * 0.86f, r * 0.25f, 360f * i / most, 360f / most, if (i < health) color else look.off)
        val within = r * 0.73f
        if (third) {
            half(x, y, within, panel.darkEco, DARK, dark = true)
            half(x, y, within, panel.lightEco, LIGHT, dark = false)
            disc(x, y, r * 0.41f, look.ground)
            label("$health", x, y + r * 0.19f, r * 0.55f, INK, CENTER, bold = true)
        } else {
            disc(x, y, within, look.ground)
            val head = if (panel.changed and 1 != 0) "darkhead" else "head"
            val side = r * 1.64f
            if (!picture(head, x - side / 2, y - side / 2 - r * 0.02f, side, side)) label("$health", x, y + r * 0.25f, r * 0.7f, INK, CENTER, bold = true)
        }
    }

    /** One part of the ring, with a small gap to the next. The first begins at the top. */
    private fun Pen.segment(x: Float, y: Float, r: Float, width: Float, from: Float, degrees: Float, color: Int) {
        path.rewind()
        val gap = 4.5f
        val steps = 6
        for (i in 0..steps) {
            val angle = (from + gap + (degrees - 2 * gap) * i / steps) * PI.toFloat() / 180
            val px = x + r * sin(angle)
            val py = y - r * cos(angle)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** Half of a disc, filled from below: dark eco at the left, light eco at the right. */
    private fun Pen.half(x: Float, y: Float, r: Float, percent: Int, color: Int, dark: Boolean) {
        val side = if (dark) -1 else 1
        fun shape(from: Float) {
            path.rewind()
            // From the lowest point up along the edge to the height, and straight back.
            val steps = 20
            val top = acos((from / r).coerceIn(-1f, 1f))
            path.moveTo(x + side * 2f, y + from)
            for (i in 0..steps) {
                val angle = top * (steps - i) / steps
                path.lineTo(x + side * max(2f, r * sin(angle)), y + r * cos(angle))
            }
            path.close()
            canvas.drawPath(path, paint)
        }
        fill(look.off)
        shape(-r)
        if (percent <= 0) return
        fill(color)
        shape(r - 2 * r * percent / 100)
    }

    private fun Pen.percent(caption: String, value: Int, y: Float, h: Float, color: Int, on: Boolean) {
        val right = SIDE + SIDE_WIDTH - 20f
        label(caption, NUMBERS, y + 24f, 28f, if (on) bright(color) else look.dim, bold = true, width = right - NUMBERS)
        label("$value%", right, y + h - 10f, 58f, if (value > 0) bright(color) else look.dim, RIGHT, bold = true)
        if (on) label("ON", NUMBERS, y + h - 10f, 34f, bright(color), bold = true)
    }

    /** One kind of eco in a line from [x] on, and a bar under it. The word is bright while he is changed by it. */
    private fun Pen.ecoLine(caption: String, value: Int, x: Float, y: Float, size: Float, color: Int, on: Boolean) {
        val right = SIDE + SIDE_WIDTH - (if (x == NUMBERS) 18f else 24f)
        label(caption, x, y, size, if (on) bright(color) else look.dim, bold = true)
        label("$value%", right, y, size * 1.25f, if (value > 0) bright(color) else look.dim, RIGHT, bold = true)
        meter(x, y + size / 2, right - x, size / 2, value, 100, color)
    }

    /** What the eco is good for, of the powers he has learnt: bright when there is enough of it. */
    private fun Pen.words(powers: List<Power>, eco: Int, y: Float, color: Int) {
        // Each word gets room by its length.
        val letters = max(powers.sumOf { it.name.length + 3 }, 24)
        var x = SIDE + 8f
        for (power in powers) {
            val w = (SIDE_WIDTH - 16f) * (power.name.length + 3) / letters
            label(power.name, x + w / 2, y, 26f, if (eco >= power.eco) bright(color) else look.dim, CENTER, bold = true)
            x += w
        }
    }

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, look.off, h / 2)
        if (value > 0 && most > 0) box(x, y, (w * value / most).coerceIn(min(h, w), w), h, color, h / 2)
    }

    // ---- The guns ----

    private fun Pen.gun(v: GamePanelFrame, kind: Kind, y: Float, h: Float) {
        val panel = JakFrame(v)
        val left = panel.rounds(kind.first / 3)
        val most = panel.limit(kind.first / 3)
        val selected = panel.selected
        val inHand = selected >= 0 && selected / 3 == kind.first / 3
        val last = panel.held - 1
        // Of the three of a kind the one he used last, or the first that he has.
        val owned = (0..2).filter { panel.guns ushr kind.first + it and 1 != 0 }
        val number = if (last >= 0 && last / 3 == kind.first / 3) last else kind.first + owned.first()
        if (inHand) box(SIDE - 5f, y - 5f, SIDE_WIDTH + 10f, h + 10f, kind.color, 20f)
        box(SIDE, y, SIDE_WIDTH, h, if (inHand) look.held else look.panel, 16f)
        val right = SIDE + SIDE_WIDTH - 18f
        val color = if (left * 4 <= most) RED else INK
        label(kind.names[number - kind.first], SIDE + 18f, y + 34f, 28f, if (inHand) INK else look.dim, bold = true, width = if (h < 110f) 172f else 260f)
        // A high row has the most he can have below the rounds, and a low one beside them.
        val high = h >= 165f
        val wide = if (high) 212f else if (h < 110f) 172f else 138f
        val space = h - 70f
        if (!pictures.fitted(canvas, "gun$number", SIDE + 14f, y + 42f, wide, space)) box(SIDE + 18f, y + 42f + space / 2 - 8f, wide - 20f, 16f, kind.color, 8f)
        if (high) {
            label("$left", right, y + h - 70f, min(80f, (h - 114f) / 0.72f), color, RIGHT, bold = true, width = 150f)
            label("/ $most", right, y + h - 32f, 34f, look.dim, RIGHT, bold = true, width = 150f)
        } else {
            label("/ $most", right, y + h - 32f, 34f, look.dim, RIGHT, bold = true, width = 84f)
            label("$left", right - 88f, y + h - 32f, max(54f, min((h - 80f) / 0.72f, 72f)), color, RIGHT, bold = true, width = if (h < 110f) 100f else 122f)
        }
        if (owned.size > 1 && h >= 90f) for (i in 0..2) disc(right - 60f + i * 25f, y + 24f, 8f, if (i !in owned) look.off else if (kind.first + i == number) kind.color else look.dim)
        meter(SIDE + 14f, y + h - 20f, SIDE_WIDTH - 28f, 11f, left, most, if (color == RED) RED else kind.color)
    }

    /** Skull gems and orbs beside each other, or with much height below each other. */
    private fun Pen.counts(v: GamePanelFrame, y: Float, room: Float) {
        val panel = JakFrame(v)
        val stacked = room >= 2 * COUNTS + GAP
        val w = if (stacked) SIDE_WIDTH else (SIDE_WIDTH - GAP) / 2
        val h = min(if (stacked) (room - GAP) / 2 else room, 170f)
        fun count(caption: String, value: Int, i: Int, color: Int) {
            val x = SIDE + if (stacked) 0f else i * (w + GAP)
            val up = y + if (stacked) i * (h + GAP) else 0f
            box(x, up, w, h, look.panel, 16f)
            val size = min(h * 0.52f, 80f)
            label(caption, x + w / 2, up + 34f, 26f, look.dim, CENTER, bold = true, width = w - 20f)
            label("%,d".format(Locale.US, value), x + w / 2, up + (h + 34f + size * 0.72f) / 2, size, color, CENTER, bold = true, width = w - 24f)
        }
        count("SKULL GEMS", panel.gems, 0, GEM)
        count("ORBS", panel.orbs, 1, ORB)
    }

    private fun bright(color: Int) = if (color == DARK) VIOLET else color

    /** The colours of a game: dark steel and cyan, or the brown of the desert and its sun. */
    private class Look(
        val ground: Int, val panel: Int, val held: Int, val rim: Int, val off: Int, val dim: Int, val accent: Int,
        /** Around the maps. */
        val sea: Int,
    )

    /** A map: its size in the game, whatever that of the picture is, and the units to a pixel in two of the ways to show it. */
    private class Size(val width: Int, val height: Int, val around: Float, val close: Float)

    private fun size(number: Int): Size = when {
        !third -> if (number >= CITY_2) CITY else LEVEL
        number == 0 -> CITY
        number == 2 -> DESERT
        number == 14 -> LONG
        number in TALL_3 -> TALL
        else -> LEVEL
    }

    /** What eco lets him do: its bit in [Field.Powers], and the eco it takes, in percent. */
    private class Power(val bit: Int, val name: String, val eco: Int)

    /** The first of the three weapons with one kind of ammunition, and what the game calls them. Jak II has one of each. */
    private class Kind(val first: Int, val color: Int, vararg val names: String)

    private companion object {
        const val MAP_LEFT = 24f
        const val MAP_RIGHT = 840f
        const val SIDE = 858f
        const val SIDE_WIDTH = 398f

        /** Where the numbers beside the ring begin. */
        const val NUMBERS = SIDE + 204f
        const val EDGE = 20f
        const val RIM = 6f
        const val GAP = 12f
        const val COUNTS = 104f

        /** The least height for health and eco, and what a line of powers adds to it. */
        const val LEAST = 212f
        const val WORDS = 40f

        /** The game's signs are six to a row. These are the first of the plain discs and the small one. */
        const val SIGNS = 6
        const val DISCS = 24
        const val DOT = 6

        /** Jak II has five pictures of the city, from this one on. */
        const val CITY_2 = 20
        val TALL_3 = setOf(13, 15, 18, 19, 20, 22)
        val CITY = Size(512, 832, 2.2f, 5f)
        val LEVEL = Size(512, 416, 3f, 5f)
        val TALL = Size(512, 832, 3f, 5f)
        val LONG = Size(1024, 416, 3f, 5f)
        val DESERT = Size(768, 768, 4f, 7f)

        val STEEL = Look(
            0xff101a21.toInt(), 0xff1e2e38.toInt(), 0xff2b4250.toInt(), 0xff6f8c99.toInt(), 0xff3b515e.toInt(), 0xffa3b8c4.toInt(),
            0xff53d3e6.toInt(), 0xff39505b.toInt(),
        )
        val SAND = Look(
            0xff1c110a.toInt(), 0xff34231a.toInt(), 0xff543926.toInt(), 0xffa6763f.toInt(), 0xff5d4534.toInt(), 0xffcbb299.toInt(),
            0xfff5a83c.toInt(), 0xff2f5a5c.toInt(),
        )

        val DARK_2 = listOf(Power(1, "BOMB", 100), Power(2, "BLAST", 100), Power(3, "IMMUNE", 100), Power(4, "GIANT", 100))
        val DARK_3 = listOf(Power(1, "STRIKE", 1), Power(2, "BOMB", 50), Power(3, "BLAST", 50), Power(5, "HIDE", 1))
        val LIGHT_3 = listOf(Power(7, "HEAL", 1), Power(9, "FREEZE", 2), Power(10, "SHIELD", 3), Power(8, "FLY", 1))

        const val BLACK = 0xff000000.toInt()
        const val PLAIN = 0xffa8a8a8.toInt()
        const val SHADE = 0xc8000000.toInt()
        const val ALARM = 0xffd0281e.toInt()
        const val RED = 0xffff5d4e.toInt()
        const val GREEN = 0xff62d84e.toInt()
        const val DARK = 0xff8a3df0.toInt()
        const val VIOLET = 0xffc79bff.toInt()
        const val LIGHT = 0xff9fe8ff.toInt()
        const val GEM = 0xffffc75a.toInt()
        const val ORB = 0xfff2e3b0.toInt()
        const val ARROW = 0xffffd83a.toInt()

        /** In the order of the reading: red, yellow, blue and dark ammunition. */
        val KINDS = listOf(
            Kind(0, 0xffe8372c.toInt(), "SCATTER GUN", "WAVE CONCUSSOR", "PLASMITE RPG"),
            Kind(3, 0xfff0b429.toInt(), "BLASTER", "BEAM REFLEXOR", "GYRO BURSTER"),
            Kind(6, 0xff4db9ea.toInt(), "VULCAN FURY", "ARC WIELDER", "NEEDLE LAZER"),
            Kind(9, 0xffa884e6.toInt(), "PEACE MAKER", "MASS INVERTER", "SUPER NOVA"),
        )
    }
}
