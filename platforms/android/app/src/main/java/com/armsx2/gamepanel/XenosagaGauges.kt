// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import kotlin.math.max
import kotlin.math.min

/** Whether the game draws health in red. EP are never red. */
internal fun healthIsLow(left: Int, most: Int) = left < most / 5

/**
 * Xenosaga Episode I: the party with health, EP and the way to the next level, the points for techs, ether and skills, the money and the
 * name of the place, which the game has only in its menus. A tap on one of them shows their attacks with the buttons. In a fight there
 * are the game's gauges of the three who fight, its small map with the order of the turns, the event slot and the target, and the
 * attacks of the one whose turn it is. The pictures, the letters and the digits are the game's.
 */
internal class XenosagaGauges : GameGauges() {
    /** A part of one of the game's pictures, in the game's dots. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int)

    /** One of the party. The emulator's side says what the numbers are. */
    private class Member(v: IntArray, at: Int) {
        private val who = v[at]
        val face = who and 0xff
        val level = who ushr 8 and 0xff
        val action = who ushr 16 and 0xf
        val boosts = who ushr 20 and 0xf
        val name = who ushr 24 and 0x3f
        val front = who < 0
        val health = v[at + 1] and 0xffff
        val healthMost = v[at + 1] ushr 16
        val ether = v[at + 2] and 0xffff
        val etherMost = v[at + 2] ushr 16
        val next = v[at + 3]
        val experience = v[at + 4]
        val techPoints = v[at + 5] and 0xffff
        val etherPoints = v[at + 5] ushr 16
        val skillPoints = v[at + 6] and 0xffff
        val gauge = v[at + 6] ushr 16
        val state = v[at + 7] and 0xffff
        val icon = v[at + 7] ushr 16
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, PALE, SKY)

    /** The one whose attacks are shown outside a fight, or -1. */
    private var chosen = -1
    private var members = 0

    /** In a fight, the last of the party who had a turn, with what he could do. It stays, darker, while an enemy acts. */
    private var last: Turn? = null

    private class Turn(v: GamePanelFrame) {
        private val at = Field.Points.ordinal
        val who = Member(v.values, at + v[Field.Selected] * MEMBER)
        val ids = IntArray(ATTACKS) { v.values[at + FIGHT_ATTACKS + it / 4] ushr it % 4 * 8 and 0xff }
        val kinds = v.values[at + TURNS + 1] ushr KINDS
        val weapon = v.values[at + WEAPON]

        /** Somebody in a machine has three weapons in place of the attacks. */
        val weapons = if (weapon == MACHINE) v.values.copyOfRange(at + FIGHT_ATTACKS, at + WEAPON) else null
        val none get() = weapons?.all { it == 0 } ?: ids.all { it == 0 }
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val fights = v[Field.InFight] == 1
        if (v[Field.Members] != members || fights) {
            members = v[Field.Members]
            chosen = -1
        }
        if (!fights) last = null else if (v[Field.Selected] in 0 until members) last = Turn(v)
        return false
    }

    override fun reset() {
        chosen = -1
        members = 0
        last = null
    }

    override fun draws(pictures: Pictures): Set<Item> = if ("digits" in pictures && "ground" in pictures && "marks" in pictures) setOf(Item.Party, Item.Turns) else emptySet()

    private var namesFrom: FloatArray? = null
    private var names = emptyList<String>()
    private var regionsFrom: FloatArray? = null
    private var regions = emptyMap<Int, Pair<String, String>>()

    private fun read(pictures: Pictures) {
        val n = pictures.numbers("names")
        if (n !== namesFrom) {
            namesFrom = n
            names = List((n?.size ?: 0) / NAME) { text(n!!, it * NAME, NAME) }
        }
        val p = pictures.numbers("places")
        if (p !== regionsFrom) {
            regionsFrom = p
            regions = (0 until (p?.size ?: 0) / PLACE).associate {
                val at = it * PLACE
                p!![at].toInt() to (text(p, at + 1, PLACE_NAME) to text(p, at + 1 + PLACE_NAME, PLACE_NAME).replace("##", "#"))
            }
        }
    }

    /** Three letters to a number, each by its place in the picture of the letters. */
    private fun text(from: FloatArray, at: Int, parts: Int): String = buildString {
        for (i in at until at + parts) for (bit in intArrayOf(0, 8, 16)) append(LETTERS.getOrElse(from[i].toInt() ushr bit and 0xff) { ' ' })
    }.trim()

    private fun nameOf(it: Member) = names.getOrNull(PEOPLE_AT + it.name).orEmpty()

    // ---- Small helpers ----

    private fun Pen.cut(c: Cut, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, c.from, c.x * LARGER, c.y * LARGER, (c.x + c.w) * LARGER, (c.y + c.h) * LARGER, x, y, w, h, color)

    /** Words in the game's letters, [size] high from their upper edge [y], and narrower where they would be wider than [most]. Returns how wide they are. */
    private fun Pen.say(s: String, x: Float, y: Float, size: Float, color: Int = PALE, align: android.graphics.Paint.Align = LEFT, most: Float = 2000f): Float {
        val natural = pictures.width(SHEET, s) * WIDER * size / SHEET.height
        if (natural <= 0 || s.any { it !in LETTERS }) {
            label(s, x, y + size * .8f, size * .8f, color, align, width = most)
            return min(s.length * size * .42f, most)
        }
        val k = min(1f, most / natural)
        val w = natural * k
        val start = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
        pictures.text(canvas, SHEET, s, start, y + size * (1 - k) / 2, SHEET.width * WIDER * size * k / SHEET.height, size * k, color)
        return w
    }

    /** A number in the digits of the game's gauges, [h] high. Returns where it ends, or with RIGHT where it begins. */
    private fun Pen.number(s: String, x: Float, y: Float, h: Float, small: Boolean = false, red: Boolean = false, align: android.graphics.Paint.Align = LEFT): Float {
        val cell = if (small) 10 else 12
        val high = if (small) 13 else 16
        val w = h * cell * WIDER / high
        val start = if (align == RIGHT) x - w * s.length else x
        for ((i, it) in s.withIndex()) {
            val column = if (it == '/') 10 + (if (small) 1 else 0) else if (it == '?') 10 else it - '0'
            if (!cut(Cut(if (red) "red" else "digits", column * cell, if (small) 16 else 0, cell, high), start + i * w, y, w, h)) {
                label(s, start, y + h * .9f, h, if (red) RED else PALE, width = w * s.length)
                break
            }
        }
        return if (align == RIGHT) start else start + w * s.length
    }

    /** One of the words of the game's gauges: Hp, Ep, Ap or Bg. */
    private fun Pen.word(i: Int, x: Float, y: Float, h: Float) {
        if (!cut(Cut("digits", i * 18, 30, 18, 12), x, y, h * 1.5f * WIDER, h)) say(WORDS[i], x, y, max(h, 34f), SKY)
    }

    /** What is left of something, as a bar and in digits after its word, with how much it can be if there is room for that. */
    private fun Pen.amount(word: Int, left: Int, most: Int, x: Float, y: Float, w: Float, h: Float, color: Int, full: Boolean = true) {
        val part = if (most > 0) left.toFloat() / most else 0f
        val red = word == 0 && healthIsLow(left, most)
        word(word, x, y + h * .28f, h * .64f)
        val end = if (full) x + h * 1.15f + 4 * h * .75f * WIDER else x + w
        number("$left", end, y, h, red = red, align = RIGHT)
        val small = min(h * .76f, (x + w - end) / 5 * 1.3f / WIDER)
        if (full) number("/$most", end, y + h - small, small, small = true)
        box(x, y + h + 5f, w, 9f, BLACK, 3f)
        if (part > 0) box(x, y + h + 5f, w * min(part, 1f), 9f, if (red) RED else color, 3f)
    }

    /** A plate as in the game's menus, with a dark blue edge above. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, lit: Boolean = false) {
        if (lit) {
            box(x, y, w, h, SKY, 8f)
            box(x + 4f, y + 4f, w - 8f, h - 8f, VIOLET, 6f)
            return
        }
        box(x, y, w, h, PLATE, 6f)
        box(x, y, w, 8f, EDGE, 4f)
    }

    private fun Pen.face(it: Member, x: Float, y: Float, w: Float, h: Float) {
        // As much of the picture's width as there is room for.
        val wide = min(FACE_WIDTH.toFloat(), FACE_HEIGHT * w / h / WIDER).toInt()
        val left = ((it.face - 1) % FACE_COLUMNS * FACE_WIDTH) + (FACE_WIDTH - wide) / 2
        cut(Cut("faces", left, (it.face - 1) / FACE_COLUMNS * FACE_HEIGHT, wide, FACE_HEIGHT), x, y, w, h)
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        var y = top
        while (y < bottom) {
            box(left, y, right - left, 2f, STRIPE, 0f)
            y += 8f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val party = List(v[Field.Members].coerceIn(0, PARTY)) { Member(v.values, Field.Points.ordinal + it * MEMBER) }
        if (v[Field.InFight] == 1) fight(v, party) else rest(v, party)
    }

    // ---- Outside a fight ----

    private fun Pen.rest(v: GamePanelFrame, party: List<Member>) {
        val upper = top + 12f
        val lower = bottom - 12f
        val money = say("${v[Field.Money]} G", RIGHT_EDGE, upper, 50f, PALE, RIGHT)
        val (region, place) = regions[v[Field.Area]] ?: Pair("", "")
        val used = say(region, LEFT_EDGE, upper, 50f, PALE, most = 560f)
        say(place, LEFT_EDGE + used + 26f, upper, 50f, SKY, most = RIGHT_EDGE - LEFT_EDGE - used - money - 60f)

        val from = upper + 66f
        val few = party.size > 3
        val below = if (few) pick(200f, 230f) else 0f
        val high = lower - from - if (few) below + 14f else 0f
        val shown = if (party.size == 1) 0 else chosen
        if (shown in party.indices) {
            val it = party[shown]
            card(it, LEFT_EDGE, from, COLUMN, high)
            val x = LEFT_EDGE + COLUMN + 14f
            val more = v.values[Field.Points.ordinal + TECHS + shown * TECHS_SIZE + 1]
            val first = if (more and USUAL != 0) (it.face - 1) * 6 + 1 else 0
            attacks(IntArray(ATTACKS) { i -> if (i >= 6) byte(v, TECHS + shown * TECHS_SIZE, i - 6) else if (first > 0) first + i else 0 }, more ushr KINDS, x, from, RIGHT_EDGE - x, high)
            if (party.size > 1) onTap(LEFT_EDGE, from, RIGHT_EDGE - LEFT_EDGE, high, holds = false) { _ -> chosen = -1 }
        } else {
            val front = party.take(3)
            val step = (RIGHT_EDGE - LEFT_EDGE + 14f) / front.size
            for ((i, it) in front.withIndex()) {
                card(it, LEFT_EDGE + i * step, from, step - 14f, high)
                onTap(LEFT_EDGE + i * step, from, step - 14f, high, holds = false) { _ -> chosen = i }
            }
        }
        for ((i, it) in party.drop(3).withIndex()) {
            val x = LEFT_EDGE + i * (COLUMN + 14f)
            small(it, x, lower - below, COLUMN, below)
            onTap(x, lower - below, COLUMN, below, holds = false) { _ -> chosen = if (chosen == i + 3) -1 else i + 3 }
        }
    }

    private fun byte(v: GamePanelFrame, at: Int, i: Int) = v.values[Field.Points.ordinal + at + i / 4] ushr i % 4 * 8 and 0xff

    private fun Pen.card(it: Member, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        val lines = 330f
        if (h - lines > 380f) {
            // With so much height the name goes above the face.
            val tall = min(h - lines - 72f, (w - 40f) / FACE_SHAPE)
            face(it, x + (w - tall * FACE_SHAPE) / 2, y + 72f, tall * FACE_SHAPE, tall)
            say(nameOf(it), x + 16f, y + 14f, 50f, PALE, most = w - 170f)
            say("Lv", number("${it.level}", x + w - 12f, y + 14f, 48f, align = RIGHT) - 8f, y + 18f, 42f, TEAL, RIGHT)
        } else {
            val tall = min(h - lines, w * .62f / FACE_SHAPE)
            val wide = tall * FACE_SHAPE
            face(it, x + 4f, y + 8f, wide, tall)
            val beside = x + wide + 14f
            say(nameOf(it), beside, y + 18f, 46f, PALE, most = x + w - beside - 10f)
            say("Lv", beside, y + 78f, 40f, TEAL)
            number("${it.level}", beside + 52f, y + 72f, 50f)
        }
        val top = y + h - lines + 18f
        val inner = w - 32f
        amount(0, it.health, it.healthMost, x + 16f, top, inner, 50f, TEAL)
        amount(1, it.ether, it.etherMost, x + 16f, top + 74f, inner, 50f, BLUE)
        say("Next Lv", x + 16f, top + 150f, 40f, TEAL)
        say("${it.next}", x + 16f + inner, top + 150f, 40f, PALE, RIGHT)
        say("Exp", x + 16f, top + 192f, 40f, TEAL)
        say("${it.experience}", x + 16f + inner, top + 192f, 40f, PALE, RIGHT)
        for ((i, points) in intArrayOf(it.techPoints, it.etherPoints, it.skillPoints).withIndex()) {
            val at = x + 16f + (i + .5f) * inner / 3
            say(POINTS[i], at, top + 236f, 34f, TEAL, CENTER)
            say("$points", at, top + 266f, 41f, PALE, CENTER)
        }
    }

    /** One of those who do not fight now. */
    private fun Pen.small(it: Member, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        val wide = (h - 12f) * FACE_SHAPE
        face(it, x + 4f, y + 8f, wide, h - 12f)
        val beside = x + wide + 14f
        val room = x + w - beside - 12f
        val used = say(nameOf(it), beside, y + 14f, 40f, PALE, most = room - 90f)
        say("Lv ${it.level}", max(beside + used + 12f, x + w - 12f), y + 14f, 41f, TEAL, RIGHT)
        amount(0, it.health, it.healthMost, beside, y + 62f, room, 42f, TEAL, full = false)
        amount(1, it.ether, it.etherMost, beside, y + 128f, room, 42f, BLUE, full = false)
    }

    /**
     * What each button does: the first two with one, then those with two, and after each the tech that can follow. [kinds] has a bit for
     * each that the game has in its second colour.
     */
    private fun Pen.attacks(ids: IntArray, kinds: Int, x: Float, y: Float, w: Float, h: Float) {
        val step = h / COMBOS.size
        val high = step - 10f
        val button = min(high, 72f)
        val size = min(44f, high * .7f)
        val left = w * .48f
        for ((i, keys) in COMBOS.withIndex()) {
            val at = y + i * step
            val middle = at + (high - button / 1.1f) / 2
            val line = at + (high - size) / 2
            box(x, at, left - 8f, high, if (kinds ushr i and 1 == 0) INDIGO else MAGENTA, 6f)
            for ((k, key) in keys.withIndex()) button(key, x + 4f + k * (button + 2f), middle, button)
            val from = x + 4f + 2 * (button + 2f) + 8f
            say(names.getOrNull(ids[i]).orEmpty(), from, line, size, PALE, most = x + left - 16f - from)
            val tech = names.getOrNull(ids[i + 6]).orEmpty()
            if (ids[i + 6] == 0) continue
            box(x + left, at, w - left, high, if (kinds ushr i + 6 and 1 == 0) INDIGO else MAGENTA, 6f)
            button(CIRCLE, x + left + 4f, middle, button)
            say(tech, x + left + button + 14f, line, size, PALE, most = w - left - button - 24f)
        }
    }

    private fun Pen.button(key: Int, x: Float, y: Float, size: Float) {
        if (!cut(Cut("digits", key * 24, 47, 22, 23), x, y, size, size * 23 / 22 / WIDER)) say(KEYS[key], x + size / 2, y + size * .1f, size * .8f, SKY, CENTER)
    }

    // ---- In a fight ----

    private fun Pen.fight(v: GamePanelFrame, party: List<Member>) {
        val upper = top + 10f
        val lower = bottom - 10f
        val step = (RIGHT_EDGE - LEFT_EDGE + 10f) / 3
        val high = pick(306f, 360f)
        for ((i, it) in party.withIndex()) fighter(it, LEFT_EDGE + i * step, upper, step - 10f, high, i == v[Field.Selected])
        val k = MAP_LARGER
        val y = lower - MAP_HEIGHT * k
        map(v, RIGHT_EDGE - MAP_WIDTH * k * WIDER, y, k)
        target(v, RIGHT_EDGE - (MAP_WIDTH + SLOT_WIDTH) * k * WIDER, upper + high + 12f, y)

        val acts = v[Field.Selected] in party.indices
        val turn = (if (acts) Turn(v) else last) ?: return
        if (turn.none) return
        val from = upper + high + 14f
        val w = RIGHT_EDGE - (MAP_WIDTH + SLOT_WIDTH) * k * WIDER - 16f - LEFT_EDGE
        say(nameOf(turn.who), LEFT_EDGE + 4f, from, 46f, PALE)
        if (turn.weapons != null) {
            for ((i, it) in turn.weapons.withIndex()) if (it != 0) weapon(it, intArrayOf(SQUARE, UP, CIRCLE)[i], LEFT_EDGE, from + 58f + i * 92f, w, 82f)
        } else {
            attacks(turn.ids, turn.kinds, LEFT_EDGE, from + 58f, w, lower - from - 58f + 10f)
            if (turn.weapon != 0) weapon(turn.weapon, CIRCLE, LEFT_EDGE + w * .48f, from - 4f, w * .52f, 54f)
        }
        if (!acts) box(LEFT_EDGE, from - 4f, w, lower - from + 4f, VEIL, 0f)
    }

    /** A weapon that has a button of its own, with its rounds. */
    private fun Pen.weapon(it: Int, key: Int, x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, INDIGO, 6f)
        button(key, x + 4f, y + 2f, h)
        val rounds = (it ushr 16) - 1
        if (rounds >= 0) number("$rounds", x + w - 8f, y + (h - 38f) / 2, 38f, align = RIGHT)
        say(names.getOrNull(it and 0xffff).orEmpty(), x + h + 12f, y + (h - 44f) / 2, 44f, PALE, most = w - h - 24f - if (rounds >= 0) 80f else 0f)
    }

    /** The game's own gauges of somebody, larger: health, EP, the arrows for the AP, and the boost gauge with how often he can boost. */
    private fun Pen.fighter(it: Member, x: Float, y: Float, w: Float, h: Float, acts: Boolean) {
        plate(x, y, w, h, acts)
        val tall = h - 206f
        val wide = tall * FACE_SHAPE
        face(it, x + 6f, y + 8f, wide, tall)
        val beside = x + wide + 18f
        say(nameOf(it), beside, y + 12f, 44f, PALE, most = x + w - beside - 10f)
        if (it.icon > 0) {
            cut(Cut("states", (it.icon - 1) % 6 * 22, (it.icon - 1) / 6 * 24, 22, 24), beside, y + 58f, 44f * 22 / 24 * WIDER, 44f)
            say(names.getOrNull(it.state).orEmpty(), beside + 54f, y + 60f, 40f, PALE, most = x + w - beside - 64f)
        }
        val from = x + 10f
        val room = w - 20f
        val top = y + h - 194f
        amount(0, it.health, it.healthMost, from, top, room, 44f, TEAL)
        amount(1, it.ether, it.etherMost, from, top + 62f, room, 44f, BLUE)
        word(2, from, top + 127f, 25f)
        val arrow = min((room - 52f) / 6.5f, 40f)
        for (i in 0 until AP) {
            val at = from + 52f + i * arrow
            if (!cut(Cut("digits", if (i < it.action) 0 else 24, 97, 24, 14), at, top + 124f, arrow * 1.5f, 30f)) box(at, top + 125f, arrow - 6f, 26f, if (i < it.action) SKY else BLACK, 4f)
        }
        val low = top + 156f
        word(3, from, low + 3f, 25f)
        val gauge = room - 52f - 44f
        if (!cut(Cut("digits", 48, 99, 60, 10), from + 52f, low + 2f, gauge, 28f)) box(from + 52f, low + 2f, gauge, 28f, BLACK, 0f)
        box(from + 52f + gauge * 5 / 60, low + 10f, gauge * 50 / 60 * min(it.gauge, 100) / 100, 12f, PINK, 0f)
        number("${it.boosts}", x + w - 10f, low - 2f, 36f, align = RIGHT)
    }

    /** The target's name, its health as far as the game tells it, and what kind of enemy it is. */
    private fun Pen.target(v: GamePanelFrame, x: Float, y: Float, low: Float) {
        val it = v.values[Field.Points.ordinal + TARGET]
        val name = names.getOrNull(it and 0xffff).orEmpty()
        if (it == 0) return
        val h = 56f
        val kind = it ushr 16
        val w = RIGHT_EDGE - x
        box(x, y, w, h, GREEN, 6f)
        say(name, x + w / 2, y + 6f, 44f, PALE, CENTER, most = w - 16f)
        val health = v.values[Field.Points.ordinal + TARGET + 1]
        val at = low - 72f
        val end = if (kind > 0 && cut(KIND_MARKS[(kind - 1) % 3], RIGHT_EDGE - 56f, at, 56f, 56f)) RIGHT_EDGE - 60f else RIGHT_EDGE
        number(if (health < 0) "????" else "$health", end, at + 2f, 50f, small = health < 0, align = RIGHT)
    }

    /** The game's small map: who stands where, the target, the order of the turns, and the event slot beside it. [k] is the height of one of its dots. */
    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val at = Field.Points.ordinal
        val kx = k * WIDER
        fun put(c: Cut, px: Float, py: Float, color: Int = 0) = cut(c, x + px * kx, y + py * k, c.w * kx, c.h * k, color)
        for (i in 0..3) {
            canvas.save()
            canvas.scale(if (i and 1 == 0) 1f else -1f, if (i and 2 == 0) 1f else -1f, x + MAP_WIDTH * kx / 2, y + MAP_HEIGHT * k / 2)
            val there = cut(GROUND_QUARTER, x, y, 64 * kx, 64 * k)
            canvas.restore()
            if (!there) {
                box(x, y, MAP_WIDTH * kx, MAP_HEIGHT * k, INDIGO)
                break
            }
        }
        put(SLOT_FRAME, -24f, 56f)
        val slot = byte(v, TURNS, TURN_PLACES) - 1
        if (slot in SLOTS.indices && !put(SLOTS[slot], -20.5f, 80f)) say(SLOT_LETTERS[slot], x - 12 * kx, y + 94 * k, 44f, SKY, CENTER)

        for (i in 0 until MARKS) {
            val mark = v.values[at + MARKS_AT + i]
            if (mark ushr 20 and 1 == 0) continue
            val px = (mark and 0xff).toFloat()
            val py = (mark ushr 8 and 0xff).toFloat()
            if (mark ushr 19 and 1 != 0) {
                line(x + (px + 8) * kx, y + (py + 8) * k, x + 70 * kx, y - 4 * k, LIME, 4f)
                line(x + 70 * kx, y - 4 * k, x + MAP_WIDTH * kx, y - 4 * k, LIME, 4f)
            }
            canvas.save()
            if (mark ushr 16 and 1 != 0) canvas.scale(1f, -1f, x + (px + 8) * kx, y + (py + 8) * k)
            put(TRIANGLE, px, py, COLOURS[(mark ushr 17 and 3) % 3])
            canvas.restore()
        }
        for (i in TURN_PLACES - 1 downTo 0) {
            val face = byte(v, TURNS, i)
            if (face == 0) continue
            val (px, py) = SPOTS[i]
            put(if (face <= FACES) Cut("marks", (face - 1) % 3 * 21, (face - 1) / 3 * 25, 20, 24) else Cut("marks", 128 + (face - FACES - 1) % 3 * 21, 0, 20, 24), px, py)
            if (i == 0 || i == TURN_PLACES - 1) put(FIRST_FRAME, px - 4, py - 4) else put(FRAME, px - 2, py - 2)
        }
    }

    private companion object {
        private val LEFT = android.graphics.Paint.Align.LEFT
        private val RIGHT = android.graphics.Paint.Align.RIGHT
        private val CENTER = android.graphics.Paint.Align.CENTER

        // The numbers of GamePanels.h for this game.
        private const val PARTY = 6
        private const val MEMBER = 8
        private const val TURNS = 48
        private const val TURN_PLACES = 5
        private const val FACES = 12
        private const val TARGET = 50
        private const val MARKS_AT = 52
        private const val MARKS = 8
        private const val FIGHT_ATTACKS = 60
        private const val ATTACKS = 12
        private const val TECHS = 48
        private const val TECHS_SIZE = 2
        private const val MACHINE = -1
        private const val WEAPON = 63
        private const val PEOPLE_AT = 98
        private const val NAME = 6
        private const val PLACE_NAME = 4
        private const val PLACE = 1 + 2 * PLACE_NAME
        private const val LARGER = 3

        /** The game's picture is 512 dots wide, and each dot is wider than high. */
        private const val WIDER = 7f / 6
        private const val AP = 6

        private const val KINDS = 16
        private const val USUAL = 1 shl 28

        /** The order of the letters in their picture, 25 to a row. Those that no name has are left out here. */
        private val LETTERS = buildString {
            append(" 0123456789").append(('A'..'Z').joinToString("")).append(('a'..'z').joinToString(""))
            while (length < 250) append('\uE000' + length)
            for ((at, letter) in mapOf(147 to '.', 152 to '\'', 175 to '/', 177 to '·', 191 to '#', 195 to '-')) setCharAt(at, letter)
        }
        private val SHEET = Sheet("letters", LETTERS, 25, 30, 54, shaped = true, gap = 2, space = 18)

        private const val FACE_COLUMNS = 6
        private const val FACE_WIDTH = 64
        private const val FACE_HEIGHT = 93
        private const val FACE_SHAPE = FACE_WIDTH * WIDER / FACE_HEIGHT
        private val WORDS = listOf("Hp", "Ep", "Ap", "Bg")
        private val POINTS = listOf("T.Pts", "E.Pts", "S.Pts")

        private const val CIRCLE = 0
        private const val SQUARE = 1
        private const val UP = 2
        private val KEYS = listOf("O", "Sq", "Tr", "X")
        private val COMBOS = listOf(listOf(SQUARE), listOf(UP), listOf(SQUARE, SQUARE), listOf(SQUARE, UP), listOf(UP, UP), listOf(UP, SQUARE))

        private val GROUND_QUARTER = Cut("ground", 1, 1, 63, 63)
        private val SLOT_FRAME = Cut("marks", 64, 50, 24, 78)

        /** Nothing, critical hits, boost and more points: they come in this order. */
        private val SLOTS = listOf(Cut("marks", 90, 48, 17, 45), Cut("marks", 90, 1, 17, 45), Cut("marks", 110, 1, 17, 45), Cut("marks", 110, 48, 17, 45))
        private val SLOT_LETTERS = listOf("", "C", "B", "P")
        private val TRIANGLE = Cut("marks", 128, 62, 16, 16)
        private val FRAME = Cut("marks", 128, 32, 24, 28)
        private val FIRST_FRAME = Cut("marks", 152, 64, 28, 33)

        /** Biological, Gnosis and machine. */
        private val KIND_MARKS = listOf(Cut("marks", 176, 32, 16, 16), Cut("marks", 160, 48, 16, 16), Cut("marks", 176, 48, 16, 16))

        /** Where the faces are on the small map. The last is that of the one who boosts. */
        private val SPOTS = listOf(16f to 60f, 41f to 60f, 66f to 60f, 91f to 60f, -21f to 26f)
        private const val MAP_WIDTH = 127
        private const val MAP_HEIGHT = 140
        private const val SLOT_WIDTH = 24
        private const val MAP_LARGER = 2.75f

        private const val LEFT_EDGE = 12f
        private const val RIGHT_EDGE = 1268f
        private const val COLUMN = 409f

        private const val GROUND = 0xff15181d.toInt()
        private const val STRIPE = 0xff1b1f25.toInt()
        private const val VEIL = 0x9015181d.toInt()
        private const val PLATE = 0xff2b3036.toInt()
        private const val EDGE = 0xff0d3a5c.toInt()
        private const val VIOLET = 0xff5a5cc0.toInt()
        private const val SKY = 0xff7be3f2.toInt()
        private const val PALE = 0xffeef1f2.toInt()
        private const val TEAL = 0xff8fd0c0.toInt()
        private const val BLUE = 0xff4f8ff0.toInt()
        private const val PINK = 0xfff0287c.toInt()
        private const val GREEN = 0xff1f5a2c.toInt()
        private const val INDIGO = 0xff302f78.toInt()
        private const val MAGENTA = 0xff6e2763.toInt()
        private const val BLACK = 0xff07090b.toInt()
        private const val RED = 0xffff0000.toInt()
        private const val LIME = 0xff30e090.toInt()
        private val COLOURS = intArrayOf(0xff20d040.toInt(), 0xffe0d020.toInt(), 0xffe03030.toInt())
    }
}
