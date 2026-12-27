// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Final Fantasy X. Walking, the page has the game's small map as a large one, with his way, and the party beside it. In a fight
 * the ones who fight are large, and the turns to come stand beside them in the order of the game's own window.
 */
internal class FantasyGauges : GameGauges() {
    /** Whether the map shows what is around him and not all of the place. */
    private var near = false

    /** The outline of the floor, which every place has its own of. The marks from the window of turns stay. */
    override val ofScene get() = GamePanelNative.DISC_PART shl 1

    override fun stays(name: String): Boolean = name != "floor"

    override fun draws(pictures: Pictures): Set<Item> =
        setOfNotNull(Item.Party, Item.Turns, Item.Map.takeIf { "floor" in pictures })

    override val bar = BarColours(GROUND, INK, CYAN)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val party = List(v[Field.Members]) { Member(v, it) }
        when {
            v[Field.InFight] != 0 -> fight(v, party)
            v[Field.Scene] != 0 && "floor" in pictures -> {
                val width = pick(640f, 680f)
                val under = pick(82f, 90f)
                window(LEFT, first, width, last - first)
                place(v, LEFT + 26f, first + pick(56f, 62f), width - 52f)
                map(v, LEFT + 14f, first + under, width - 28f, last - first - under - pick(84f, 94f))
                label(I18n.get("secondScreen.gauges.tapZoom"), LEFT + 26f, last - pick(32f, 34f), pick(24f, 28f), DIM, bold = true, width = pick(240f, 268f))
                money(v, LEFT + width - 26f, last - pick(28f, 32f))
                onTap(LEFT, first, width, last - first, holds = false) { near = !near }
                val x = LEFT + width + pick(16f, 12f)
                rows(party, x, first, RIGHT_EDGE - x, last - first)
            }
            else -> {
                window(LEFT, first, RIGHT_EDGE - LEFT, 92f)
                place(v, LEFT + 26f, first + 61f, 760f)
                money(v, RIGHT_EDGE - 26f, first + 61f)
                val half = (RIGHT_EDGE - LEFT - GAP) / 2
                val top = first + 92f + GAP
                val left = (party.size + 1) / 2
                rows(party.take(left), LEFT, top, half, last - top)
                rows(party.drop(left), LEFT + half + GAP, top, half, last - top)
            }
        }
    }

    private fun Pen.window(x: Float, y: Float, w: Float, h: Float, rim: Int = RIM) {
        box(x, y, w, h, rim, 14f)
        box(x + 3f, y + 3f, w - 6f, h - 6f, WINDOW, 12f)
    }

    private fun Pen.place(v: GamePanelFrame, x: Float, baseline: Float, w: Float) =
        label(v.text(REST, PLACE_SIZE), x, baseline, pick(42f, 48f), INK, bold = true, width = w)

    private fun Pen.money(v: GamePanelFrame, right: Float, baseline: Float) {
        label("GIL", right, baseline, pick(26f, 30f), DIM, RIGHT, bold = true)
        label("%,d".format(Locale.US, v[Field.Money]), right - pick(56f, 64f), baseline, pick(42f, 50f), GOLD, RIGHT, bold = true, width = pick(380f, 330f))
    }

    // ---- The party ----

    /** White, or as the game warns of it: yellow under a half, and red for someone who is down. */
    private fun colour(member: Member): Int = when {
        member.health == 0 -> RED
        member.health * 2 < member.mostHealth -> YELLOW
        else -> INK
    }

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, OFF, h / 2)
        if (value > 0 && most > 0) box(x, y, (w * value / most).coerceIn(min(h, w), w), h, color, h / 2)
    }

    /** The mark that the game has for someone in its window of turns, or a letter in its place. */
    private fun Pen.face(mark: String, name: String, x: Float, y: Float, w: Float, down: Boolean = false) {
        val h = w * FACE_RATIO
        box(x - 2f, y - 2f, w + 4f, h + 4f, RIM, 5f)
        if (!picture(mark, x, y, w, h)) {
            box(x, y, w, h, if (mark == AEON) VIOLET else DEEP, 4f)
            label(name.take(1), x + w / 2, y + h * .8f, h * .84f, INK, CENTER, bold = true)
        }
        if (down) box(x, y, w, h, SHADE, 4f)
    }

    /** One below the other, each with all that the game's own menu has of them. */
    private fun Pen.rows(party: List<Member>, x: Float, y: Float, w: Float, h: Float) {
        val each = min((h + GAP) / party.size.coerceAtLeast(1) - GAP, pick(150f, 285f))
        party.forEachIndexed { i, member ->
            val top = y + i * (each + GAP)
            if (high) return@forEachIndexed highRow(member, x, top, w, each)
            val s = each / 98f
            window(x, top, w, each)
            val face = min(96f * s, 128f)
            face(member.mark, member.name, x + 16f, top + (each - face * FACE_RATIO) / 2, face, member.health == 0)
            val left = x + face + 34f
            val right = x + w - 18f
            val text = min(s, 1.2f)
            label(member.name, left, top + 38f * s, 34f * text, if (member.health == 0) RED else INK, bold = true, width = 150f)
            if (member.levels > 0) label("S.LV ${member.levels}", left, top + 74f * s, 26f * text, CYAN, bold = true, width = 150f)
            val values = left + 160f
            pair("HP", member.health, member.mostHealth, colour(member), values, right, top + 38f * s, 34f * text)
            pair("MP", member.magic, member.mostMagic, INK, values, right, top + 71f * s, 28f * text)
            meter(values, top + 80f * s, right - values, 8f, member.overdrive, 100, if (member.overdrive == 100) FULL else GOLD)
        }
    }

    /** In a high page the name is below the face, and the values have the rest of the width. */
    private fun Pen.highRow(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val s = h / 157f
        val face = 124f
        face(member.mark, member.name, x + 16f, y + 16f * s, face, member.health == 0)
        label(member.name, x + 16f + face / 2, y + h - 18f * s, 36f, if (member.health == 0) RED else INK, CENTER, bold = true, width = face + 14f)
        val left = x + face + 40f
        val right = x + w - 18f
        val text = min(s, 1.25f)
        pair("HP", member.health, member.mostHealth, colour(member), left, right, y + 52f * s, 48f * text)
        pair("MP", member.magic, member.mostMagic, INK, left, right, y + 97f * s, 45f * text)
        var from = left
        if (member.levels > 0) {
            label("S.LV ${member.levels}", left, y + 141f * s, 33f, CYAN, bold = true)
            from += 130f
        }
        meter(from, y + 124f * s, right - from, 14f, member.overdrive, 100, if (member.overdrive == 100) FULL else GOLD)
    }

    /** What is left of how much. */
    private fun Pen.pair(caption: String, value: Int, most: Int, color: Int, x: Float, right: Float, baseline: Float, size: Float) {
        label(caption, x, baseline, size * .76f, if (caption == "HP") HEALTH else MAGIC, bold = true)
        val middle = right - (right - x) * .36f
        label("$value", middle, baseline, size, color, RIGHT, bold = true, width = (right - x) * .42f)
        label("/ $most", right, baseline, size * .72f, DIM, RIGHT, bold = true, width = (right - x) * .33f)
    }

    // ---- The fight ----

    private fun Pen.fight(v: GamePanelFrame, party: List<Member>) {
        val front = party.filter { it.front }
        val back = party.filter { !it.front }
        // Four are too narrow for a name beside the face.
        val low = pick(116f, if (back.size > 3) 190f else 150f)
        val bottom = if (back.isEmpty()) last else last - low - GAP
        val one = front.singleOrNull()
        if (high && one != null) alone(one, LEFT, first, 820f, bottom - first, v[Field.Selected] == 0)
        else front(v, front, bottom)
        val w = (820f + GAP) / back.size.coerceAtLeast(1) - GAP
        back.forEachIndexed { i, member -> waiting(member, LEFT + i * (w + GAP), last - low, w, low) }
        turns(v, party, LEFT + 820f + GAP + 4f, first, RIGHT_EDGE - LEFT - 824f - GAP, last - first)
    }

    /** Those who fight, below each other down to [bottom]. */
    private fun Pen.front(v: GamePanelFrame, front: List<Member>, bottom: Float) {
        // One or two are drawn larger, in the middle.
        val each = min((bottom - first + GAP) / front.size.coerceAtLeast(1) - GAP, if (front.size == 1) 340f else pick(300f, 420f))
        val top = (first + bottom - front.size * (each + GAP) + GAP) / 2
        front.forEachIndexed { i, member -> fighter(member, LEFT, top + i * (each + GAP), 820f, each, v[Field.Selected] == i) }
    }

    /** One who fights without the others, or an aeon. In a high page there is room for numbers of twice the size. */
    private fun Pen.alone(member: Member, x: Float, y: Float, w: Float, h: Float, chosen: Boolean) {
        window(x, y, w, h, if (chosen) GOLD else RIM)
        val left = x + 36f
        val right = x + w - 36f
        val middle = left + (right - left) * .6f
        face(member.mark, member.name, left, y + h * .05f, 340f, member.health == 0)
        label(member.name, left + 380f, y + h * .05f + 140f, 92f, if (member.health == 0) RED else INK, bold = true, width = right - left - 380f)
        fun values(caption: String, value: Int, most: Int, captionColor: Int, color: Int, baseline: Float, size: Float) {
            label(caption, left, baseline, 52f, captionColor, bold = true)
            label("$value", middle, baseline, size, color, RIGHT, bold = true, width = middle - left - 100f)
            label("/ $most", middle + 20f, baseline, size * .52f, DIM, bold = true, width = right - middle - 20f)
        }
        values("HP", member.health, member.mostHealth, HEALTH, colour(member), y + h * .53f, 170f)
        values("MP", member.magic, member.mostMagic, MAGIC, INK, y + h * .69f, 116f)
        val full = member.overdrive == 100
        meter(left, y + h * .755f, right - left, 30f, member.overdrive, 100, if (full) FULL else GOLD)
        states(member, full, left, right, y + h * .88f, 46f)
    }

    /** One who fights. The one whose command is being chosen stands out. */
    private fun Pen.fighter(member: Member, x: Float, from: Float, w: Float, h: Float, chosen: Boolean) {
        window(x, from, w, h, if (chosen) GOLD else RIM)
        // It is as wide as it can be at 1.7, and then in the middle of its window.
        val s = min(h / 200f, 1.7f)
        val y = from + (h - 200 * s) / 2
        val face = 170f * min(s, 1.5f)
        face(member.mark, member.name, x + 22f, y + 18f * s, face, member.health == 0)
        val under = y + 18f * s + face * FACE_RATIO
        label(member.name, x + 22f + face / 2, under + 46f * s, 42f * min(s, 1.5f), if (member.health == 0) RED else INK, CENTER,
            bold = true, width = face + 20f)

        val left = x + face + 56f
        val right = x + w - 24f
        val middle = left + (right - left) * .62f
        fun values(caption: String, value: Int, most: Int, captionColor: Int, color: Int, baseline: Float, size: Float) {
            label(caption, left, baseline, 31f * s, captionColor, bold = true)
            label("$value", middle, baseline, size * s, color, RIGHT, bold = true, width = middle - left - 62f * s)
            label("/ $most", middle + 14f * s, baseline, size * .56f * s, DIM, bold = true, width = right - middle - 14f * s)
        }
        values("HP", member.health, member.mostHealth, HEALTH, colour(member), y + 76f * s, 74f)
        values("MP", member.magic, member.mostMagic, MAGIC, INK, y + 126f * s, 46f)
        val full = member.overdrive == 100
        meter(left, y + 141f * s, right - left, 14f * s, member.overdrive, 100, if (full) FULL else GOLD)
        states(member, full, left, right, y + 184f * s, 28f * min(s, 1.3f))
    }

    /** What is the matter with someone, the bad first. A full overdrive has its word here as long as there is room. */
    private fun Pen.states(member: Member, full: Boolean, left: Float, right: Float, baseline: Float, size: Float) {
        val states = member.states.sortedBy { it.good }
        val shown = if (states.size <= MOST_STATES) states else states.take(MOST_STATES - 1)
        val words = shown.map { it.label!! to if (it.good) GREEN else SICK } +
            (if (shown.size < states.size) listOf("+${states.size - shown.size}" to DIM) else emptyList()) +
            (if (states.isEmpty() && full) listOf("OVERDRIVE" to FULL) else emptyList())
        val w = (right - left) / max(words.size, 3)
        words.forEachIndexed { i, (word, color) -> label(word, left + i * w, baseline, size, color, bold = true, width = w - 12f) }
    }

    /** One who can take the place of another. */
    private fun Pen.waiting(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val face = min(w * .36f, 84f)
        face(member.mark, member.name, x + 12f, y + pick(14f, 16f), face, member.health == 0)
        if (h > 180) {
            val right = x + w - 14f
            label("${member.magic}", right, y + 52f, 38f, MAGIC, RIGHT, bold = true, width = w - face - 38f)
            label(member.name, x + 12f, y + 106f, 38f, if (member.health == 0) RED else INK, bold = true, width = w - 26f)
            label("${member.health}", x + 12f, y + 158f, 46f, colour(member), bold = true, width = w - 26f)
            meter(x + 12f, y + h - 18f, w - 24f, 8f, member.overdrive, 100, if (member.overdrive == 100) FULL else GOLD)
            return
        }
        label(member.name, x + face + 26f, y + pick(48f, 56f), pick(28f, 34f), if (member.health == 0) RED else INK, bold = true, width = w - face - 38f)
        label("${member.health}", x + 12f, y + pick(96f, 122f), pick(28f, 42f), colour(member), bold = true, width = w * .5f)
        label("${member.magic}", x + w - 14f, y + pick(96f, 122f), pick(26f, 38f), MAGIC, RIGHT, bold = true, width = w * .32f)
        val thick = pick(5f, 8f)
        meter(x + 12f, y + h - thick - 8f, w - 24f, thick, member.overdrive, 100, if (member.overdrive == 100) FULL else GOLD)
    }

    private fun Pen.turns(v: GamePanelFrame, party: List<Member>, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val each = (h - 24f) / TURNS
        val face = pick(74f, 92f)
        for (i in 0 until TURNS) {
            val turn = Turn(v, i)
            val top = y + 12f + i * each
            val faceY = top + (each - face * FACE_RATIO) / 2 - 1f
            if (turn.nobody) {
                // Before the first command of a fight, or of an aeon, nobody knows them.
                box(x + 18f, faceY, face, face * FACE_RATIO, DEEP, 4f)
                continue
            }
            // The first one has it now, but between two commands the game does not go on with the list.
            val now = i == 0 && v[Field.Selected] >= 0
            if (now) box(x + 8f, top, w - 16f, each - 2f, NOW, 8f)
            val name = turn.foe ?: party.find { it.mark == turn.mark }?.name ?: ""
            face(turn.mark, if (turn.foe != null) "" else name, x + 18f, faceY, face)
            turn.sign?.let { sign ->
                // Where the game itself puts it on the picture, which is 30 of the game's pixels wide here.
                val k = face / 30
                val letter = turn.badge == Badge.Letter
                val there = if (letter) picture("letter${turn.number}", x + 18f + 15 * k, faceY + 7 * k, 16 * k, 16 * k)
                else picture("number${turn.number}", x + 18f + 11 * k, faceY + 3 * k, 8 * k, 16 * k)
                if (!there) label(sign, x + 18f + face / 2, faceY + face * FACE_RATIO - 6f, 38f, GOLD, CENTER, bold = true)
            }
            label(name, x + face + 38f, top + each * .68f, if (now) pick(32f, 42f) else pick(28f, 36f), if (turn.foe != null) FOE else INK, bold = true,
                width = w - face - 54f)
        }
    }

    // ---- The map ----

    /** The floor of the place turned as the game turns it, so that up on the stick is up here. */
    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val corners = pictures.numbers("floor") ?: return
        val angle = v[Field.Turned] * PI.toFloat() / 180
        val across = cos(angle)
        val down = sin(angle)
        fun right(e: Float, n: Float) = e * across + n * down
        fun below(e: Float, n: Float) = e * down - n * across

        canvas.save()
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + h)
        path.lineTo(x, y + h)
        path.close()
        canvas.clipPath(path)
        canvas.drawColor(DEEP)
        for (i in 1..5) {
            line(x + w * i / 6, y, x + w * i / 6, y + h, GRID)
            line(x, y + h * i / 6, x + w, y + h * i / 6, GRID)
        }

        val count = corners.size / CORNER_SIZE
        val east = v[Field.East].toFloat()
        val north = v[Field.North].toFloat()
        val px = right(east, north)
        val py = below(east, north)
        // All of the place with him in it, or what is around him.
        var low = px
        var high = px
        var top = py
        var bottom = py
        for (i in 0 until count) {
            val cx = right(corners[i * CORNER_SIZE], corners[i * CORNER_SIZE + 1])
            val cy = below(corners[i * CORNER_SIZE], corners[i * CORNER_SIZE + 1])
            low = min(low, cx)
            high = max(high, cx)
            top = min(top, cy)
            bottom = max(bottom, cy)
        }
        val whole = min((w - 2 * MARGIN) / max(high - low, 1f), (h - 2 * MARGIN) / max(bottom - top, 1f))
        val k = if (near) whole * ZOOM else whole
        val mx = if (near) px else (low + high) / 2
        val my = if (near) py else (top + bottom) / 2
        fun screenX(e: Float, n: Float) = x + w / 2 + (right(e, n) - mx) * k
        fun screenY(e: Float, n: Float) = y + h / 2 + (below(e, n) - my) * k
        fun cornerX(i: Int) = screenX(corners[i * CORNER_SIZE], corners[i * CORNER_SIZE + 1])
        fun cornerY(i: Int) = screenY(corners[i * CORNER_SIZE], corners[i * CORNER_SIZE + 1])
        fun starts(i: Int) = i == count || corners[i * CORNER_SIZE + 2] != 0f
        fun open(i: Int) = corners[i * CORNER_SIZE + 3] != 0f

        path.rewind()
        for (i in 0 until count) {
            if (starts(i)) {
                if (i > 0) path.close()
                path.moveTo(cornerX(i), cornerY(i))
            } else {
                path.lineTo(cornerX(i), cornerY(i))
            }
        }
        path.close()
        fill(FLOOR)
        canvas.drawPath(path, paint)
        // The edge has gaps where the floor goes on outside of the map.
        path.rewind()
        var first = 0
        for (i in 0 until count) {
            if (starts(i)) first = i
            if (open(i)) continue
            val next = if (starts(i + 1)) first else i + 1
            path.moveTo(cornerX(i), cornerY(i))
            path.lineTo(cornerX(next), cornerY(next))
        }
        stroke(SHORE, 3f)
        canvas.drawPath(path, paint)

        val hx = screenX(east, north)
        val hy = screenY(east, north)
        // The way is on top of the others.
        for (i in v[Field.Nearby] - 1 downTo 0) {
            val mark = Mark(v, i)
            val sx = screenX(mark.east, mark.north)
            val sy = screenY(mark.east, mark.north)
            if (mark.form == Form.Goal) goal(sx, sy, hx, hy, x + RIM_GAP, y + RIM_GAP, x + w - RIM_GAP, y + h - RIM_GAP)
            else if (mark.form == Form.Disc) disc(sx, sy, 10f, COLOURS[mark.colour])
            else box(sx - 11f, sy - 11f, 22f, 22f, COLOURS[mark.colour], 4f)
        }
        stroke(RING, 4f)
        canvas.drawCircle(hx, hy, 32f, paint)
        arrow(hx, hy, (v[Field.Facing] + v[Field.Turned]).toFloat(), 22f, YELLOW)
        canvas.restore()
    }

    /** Where to go: on its place, or at the rim of the map in its direction from him. */
    private fun Pen.goal(x: Float, y: Float, fromX: Float, fromY: Float, left: Float, top: Float, right: Float, bottom: Float) {
        val sx = x.coerceIn(left, right)
        val sy = y.coerceIn(top, bottom)
        disc(sx, sy, 27f, WAY_GLOW)
        if (sx == x && sy == y) {
            disc(sx, sy, 17f, WAY)
            disc(sx, sy, 7f, INK)
        } else {
            val degrees = atan2(x - fromX, fromY - y) * 180 / PI.toFloat()
            arrow(sx, sy, degrees, 24f, WAY)
        }
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float, size: Float, color: Int) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - size)
        path.lineTo(x + size * .68f, y + size * .72f)
        path.lineTo(x, y + size * .34f)
        path.lineTo(x - size * .68f, y + size * .72f)
        path.close()
        stroke(DEEP, 6f)
        canvas.drawPath(path, paint)
        fill(color)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    // ---- The reading ----

    /** What can be the matter with someone, in the order of the reading, GamePanels::FantasyEffect, and the game's words for it. Some are for enemies only. */
    internal enum class State(val label: String?, val good: Boolean = false) {
        Down("KO"), Zombie("ZOMBIE"), Petrified("PETRIFICATION"), Poison("POISON"), PowerBreak("POWER BREAK"), MagicBreak("MAGIC BREAK"),
        ArmorBreak("ARMOR BREAK"), MentalBreak("MENTAL BREAK"), Confused("CONFUSION"), Berserk("BERSERK"), Provoked("PROVOKE"),
        Threatened("THREATEN"), Sleep("SLEEP"), Silence("SILENCE"), Darkness("DARKNESS"), Shell("SHELL", true),
        Protect("PROTECT", true), Reflect("REFLECT", true), NulTide("NULTIDE", true), NulBlaze("NULBLAZE", true),
        NulShock("NULSHOCK", true), NulFrost("NULFROST", true), Regen("REGEN", true), Haste("HASTE", true), Slow("SLOW"),
        Scan(null), DistilPower(null), DistilMana(null), DistilSpeed(null), Nameless(null), DistilAbility(null), Shield("SHIELD", true),
        Boost("BOOST"), Eject("EJECT"), AutoLife("AUTO-LIFE", true), Curse("CURSE"), Defend("DEFEND", true), Guard("GUARD", true),
        Sentinel("SENTINEL", true), Doom("DOOM"),
    }

    /** One of the party, which the reader keeps in place of the positions: GamePanels::FantasyMember. */
    internal class Member(v: GamePanelFrame, index: Int) {
        private val at = Field.Points.ordinal + index * SIZE
        val name = v.text(index * SIZE, 2)
        val health = v.values[at + 2] and 0x1ffff
        val overdrive = v.values[at + 2] ushr 17 and 0x7f

        /** The sphere levels that are left to use. The reading of a fight has none. */
        val levels = v.values[at + 2] ushr 24 and 0x7f
        val front = v.values[at + 2] < 0
        val mostHealth = v.values[at + 3] and 0x1ffff
        val magic = v.values[at + 4] ushr 16
        val mostMagic = v.values[at + 4] and 0xffff

        /** The picture of whoever it is. */
        val mark = markOf(v.values[at + 5] ushr State.Scan.ordinal)

        /** The ones that the page has a word for. The first of them share a value with the picture, the others with the most health. */
        val states = State.entries.filter {
            val late = it.ordinal - State.Scan.ordinal
            it.label != null && (if (late < 0) v.values[at + 5] ushr it.ordinal else v.values[at + 3] ushr 17 + late) and 1 != 0
        }

        companion object {
            const val SIZE = 6
        }
    }

    /** What the game has on its mark for an enemy: GamePanels::FantasyBadge, in its order, and the picture of that. */
    internal enum class Badge(val mark: String) { Plain("plain"), Letter("letter"), Boss("boss"), BossPart("part"), Fighter("fighter") }

    /** One of the turns to come. */
    internal class Turn(v: GamePanelFrame, index: Int) {
        private val bits = v.values[Field.Points.ordinal + REST + index / 2] ushr index % 2 * 16 and 0xffff
        private val enemy = bits and ENEMY != 0
        val nobody = bits == 0
        val badge = Badge.entries.getOrElse(if (enemy) bits ushr 8 and 0x7f else 0) { Badge.Plain }
        val number = bits ushr 4 and 15

        /** The picture of whoever it is, or of the badge. */
        val mark = if (enemy) badge.mark else markOf(bits)

        /** The enemy's name, empty when there was no room for it. Null for one of the party. */
        val foe = if (!enemy) null else (bits and 15).let { if (it < FOES) v.text(FOES_AT + it * FOE_SIZE, FOE_SIZE) else "" }

        /** The letter or the number on the badge. */
        val sign = when {
            !enemy || number > 7 -> null
            badge == Badge.Letter -> "${'A' + number}"
            badge == Badge.BossPart -> "${number + 1}"
            else -> null
        }

        companion object {
            private const val ENEMY = 1 shl 15
            const val FOES = 4
            const val FOE_SIZE = 4
            private const val FOES_AT = REST + TURNS / 2
        }
    }

    /** What a mark on the map looks like: GamePanels::FantasyMark, in its order. */
    internal enum class Form { Square, Disc, Goal }

    /** One of the [Field.Nearby] marks of the game's small map, in the unit of the floor. */
    internal class Mark(v: GamePanelFrame, index: Int) {
        private val bits = v.values[Field.Points.ordinal + REST + PLACE_SIZE + index]
        val colour = bits ushr 28
        val form = Form.entries.getOrElse(bits ushr 26 and 3) { Form.Square }
        val east = (bits shl 6 shr 19) * UNIT
        val north = (bits shl 19 shr 19) * UNIT

        companion object {
            const val UNIT = 8f
        }
    }

    internal companion object {
        /** What comes after the party in the reading. */
        const val REST = 7 * Member.SIZE
        const val PLACE_SIZE = 8
        const val TURNS = 12

        /** A corner of the floor's outline: to the right and up, whether a new line starts, and whether there is no edge to the next. */
        const val CORNER_SIZE = 4

        /** The pictures by the reading's number: the seven of the party, a guest, the ten aeons with one for all, and a masked one. */
        private fun markOf(face: Int) = if (face in 9..18) AEON else "face$face"
        private const val AEON = "aeon"
        private const val FACE_RATIO = 19f / 30f
        private const val MOST_STATES = 4

        private const val ZOOM = 3f
        private const val MARGIN = 44f
        private const val RIM_GAP = 34f

        private const val LEFT = 36f

        private const val RIGHT_EDGE = 1244f
        private const val GAP = 10f

        /** Where the windows begin and end. */
        private val Pen.first get() = pick(28f, -98f)
        private val Pen.last get() = pick(772f, 898f)

        private const val GROUND = 0xff07131f.toInt()
        private const val WINDOW = 0xff10243a.toInt()
        private const val DEEP = 0xff061a20.toInt()
        private const val RIM = 0xff37567c.toInt()
        private const val OFF = 0xff274059.toInt()
        private const val INK = 0xfff2f6fb.toInt()
        private const val DIM = 0xff93abc6.toInt()
        private const val CYAN = 0xff67d8ee.toInt()
        private const val GOLD = 0xffffb648.toInt()
        private const val FULL = 0xffffe27a.toInt()
        private const val YELLOW = 0xfff5dc4a.toInt()
        private const val RED = 0xffff6157.toInt()
        private const val GREEN = 0xff86e08a.toInt()
        private const val SICK = 0xffff9fc6.toInt()
        private const val HEALTH = 0xff5fdcae.toInt()
        private const val MAGIC = 0xffd798ee.toInt()
        private const val VIOLET = 0xff3a2f9a.toInt()
        private const val FOE = 0xffffc9a0.toInt()
        private const val NOW = 0xff3c4a86.toInt()
        private const val SHADE = 0xa0061018.toInt()
        private const val GRID = 0xff143a3c.toInt()
        private const val FLOOR = 0xff3f63a8.toInt()
        private const val SHORE = 0xff9cc0ff.toInt()
        private const val RING = 0xffe07ae8.toInt()
        private const val WAY = 0xffff5a4a.toInt()
        private const val WAY_GLOW = 0x60ff5a4a

        /** The game's colours for its marks, a little brighter. */
        private val COLOURS = intArrayOf(
            0xff808080.toInt(), 0xffff6a6a.toInt(), 0xff5ee06a.toInt(), 0xfff5dc4a.toInt(), 0xff6a7aff.toInt(), 0xffe07ae8.toInt(), 0xff5ee0e0.toInt(),
            0xffffffff.toInt(), 0xffb0b0b0.toInt(), 0xffff9a9a.toInt(), 0xff9aff9a.toInt(), 0xffffff9a.toInt(), 0xff9a9aff.toInt(), 0xffff9aff.toInt(),
            0xff9affff.toInt(), 0xffffffff.toInt(),
        )
    }
}
