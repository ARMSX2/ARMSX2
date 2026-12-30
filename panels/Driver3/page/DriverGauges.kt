// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Driv3r: the city as in the game's pause menu, with the player, his goal and the police, and beside it, in the dark strip that the
 * menu has there, his health, his felony and the damage of the car, how fast it is, what he has in his hands and the clock.
 */
internal class DriverGauges : GameGauges() {
    override val mapColumns: Int get() = 8

    /** The rest belongs to a city. */
    override fun stays(name: String): Boolean = name == "title" || name == "letters" || name in ICONS || name.startsWith("weapon")

    /** Whether the map shows what is near him, and not the whole city. */
    private var near = false
    private val turn = MapTurn()

    /** How many marks the last reading had, and the marks. */
    private val marks = IntArray(1 + MARKS * Driver3Frame.MARK_SIZE)
    private var kept = false

    /**
     * In every update the game empties its marks and writes them again. A reading in between has none of them, or not all, so when
     * there are fewer than before, those from before are shown for this one reading.
     */
    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val panel = Driver3Frame(v)
        turn.sample(v)
        kept = !kept && panel.nearby < marks[0]
        if (kept) {
            v.values[Field.Nearby.ordinal] = marks[0]
            marks.copyInto(v.values, Field.Points.ordinal, 1)
        } else {
            marks[0] = panel.nearby
            v.values.copyInto(marks, 1, Field.Points.ordinal, Field.Points.ordinal + MARKS * Driver3Frame.MARK_SIZE)
        }
        return false
    }

    override fun reset() {
        marks[0] = 0
        kept = false
    }

    /** The game keeps its small map until the city is on the panel. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Heat, Item.Energy, Item.Weapon, Item.Speed, Item.Clock, Item.Foe) + if (pictures.hasStreets) setOf(Item.Map) else emptySet()

    override val bar = BarColours(STRIP, INK, YELLOW)

    private val Pen.split get() = pick(SPLIT, 780f)

    override fun Pen.ground() {
        canvas.drawColor(STRIP)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = Driver3Frame(v)
        map(v)
        // The line that the menu has between the two.
        box(split, top, 5f, bottom - top, INK, 0f)

        val x = split + 30f
        val w = right - 30f - x
        // With two gauges of the mission below there is no room for the title.
        val up = if (panel.driverMeters > 1) 170f else 0f
        if (up == 0f && !picture("title", x + (w - 330f) / 2, at(0f), 330f, 165f)) write("DRIV3R", x + w / 2, at(110f), 96f, YELLOW, CENTER, w)
        var y = at(190f - up)
        val step = 74f * tall
        if (v.shows(HEALTH)) meter("health", "HEALTH", panel.health, 1000 - panel.health, x, y, w)
        val hunted = panel.chase != 0 && panel.heat >= FELONY_MARK * 1000
        if (v.shows(FELONY)) meter("felony", "FELONY", panel.heat, if (hunted) ALARM else 999, x, y + step, w, FELONY_MARK)
        val damage = 1000 - panel.condition
        if (v.shows(DAMAGE)) meter("damage", "DAMAGE", damage, damage, x, y + step * 2, w)
        y += step * 3 + 6f * tall
        // Below: what he drives or, on foot, what he holds, and under it the clock or what the mission watches.
        if (panel.vehicle != 0) speed(v, x, y, w) else weapon(v, x, y, w)
        extra(v, x, at(660f - up), w)
    }

    // ---- The strip -----------------------------------------------------------------------------

    /** Writes with the game's own letters, on the baseline [y] and as high as [label] would, or with that one without them. */
    private fun Pen.write(
        s: String, x: Float, y: Float, size: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
    ) {
        val wide = pictures.width(LETTERS, s)
        if (wide > 0) {
            val k = min(size * .72f / CAPITAL, width / wide)
            val from = when (align) { RIGHT -> x - wide * k; CENTER -> x - wide * k / 2; else -> x }
            if (pictures.text(canvas, LETTERS, s, from, y - BASELINE * k, LETTERS.width * k, LETTERS.height * k, color)) return
        }
        label(s, x, y, size, color, align, bold = true, width = width)
    }

    /** One of the up to three bars that the game has at the left, with its icon. The colour goes from green to red with [danger], and at [ALARM] the
     *  game lets the bar flash. */
    private fun Pen.meter(icon: String, name: String, level: Int, danger: Int, x: Float, y: Float, w: Float, mark: Float = -1f) {
        val from = x + 120f
        // The icons have their picture in the left part, and a shadow beside it.
        if (!pictures.part(canvas, icon, 0, 0, ICON, 32, x - 10f, y - 6f, ICON * 2f, 64f, 0)) label(name, from - 12f, y + 36f, 26f, INK, RIGHT, bold = true, width = 112f)
        bar(from, y + 4f, x + w - from, level, danger, mark)
    }

    private fun Pen.bar(x: Float, y: Float, w: Float, level: Int, danger: Int, mark: Float = -1f, high: Float = 42f) {
        val inside = high - 10f
        box(x, y, w, high, INK, 0f)
        box(x + 5f, y + 5f, w - 10f, inside, EMPTY, 0f)
        if (level > 0) box(x + 5f, y + 5f, (w - 10f) * level.coerceIn(10, 1000) / 1000, inside, if (danger >= ALARM) FLASH else between(GREEN, RED, danger / 850f), 0f)
        if (mark >= 0) box(x + 5f + (w - 10f) * mark, y + 5f, 4f, inside, INK, 0f)
    }

    private fun Pen.speed(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val panel = Driver3Frame(v)
        write("${panel.speed}", x + w - 128f, y + 124f * tall, 150f * tall, INK, RIGHT, w - 128f)
        write(if (panel.miles != 0) "MPH" else "KPH", x + w, y + 124f * tall, 44f, YELLOW, RIGHT, 118f)
        if (panel.held == 0) return
        val low = y + 138f * tall
        gun(v, x, low, 150f, 70f, named = false)
        write(rounds(v), x + w, low + 50f, 48f, INK, RIGHT, w - 170f)
    }

    private fun Pen.weapon(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        if (Driver3Frame(v).held == 0) return
        gun(v, x, y, w * .7f, 170f * tall)
        write(rounds(v), x + w, y + 230f * tall, 96f, INK, RIGHT, w)
    }

    /** The game's picture of the weapon, as large as it fits, at the left. Without it there is the weapon's name, where that has the room. */
    private fun Pen.gun(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, named: Boolean = true) {
        val number = WEAPON_PICTURE[Driver3Frame(v).held.coerceIn(WEAPON_PICTURE.indices)]
        val name = "weapon$number"
        val wide = (pictures.widthOf(name) ?: 0) / WEAPON_HEIGHT[number - FIRST_WEAPON]
        val k = min(w / max(wide, 1f), h)
        if ((wide <= 0 || !picture(name, x, y + (h - k) / 2, k * wide, k)) && named) write(WEAPONS[number - FIRST_WEAPON], x, y + h * .6f, 34f, INK, width = w)
    }

    private fun rounds(v: GamePanelFrame) = "${Driver3Frame(v).clip}/${if (Driver3Frame(v).reserve < 0) "-" else Driver3Frame(v).reserve}"

    /** The clock of a mission or a driving game, and the gauge that the game has below it. */
    private fun Pen.extra(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val panel = Driver3Frame(v)
        val meters = panel.driverMeters.coerceIn(0, METERS)
        val clocked = v.shows(CLOCK)
        if (clocked) write(time(panel.timeLeft), x + w / 2, y + if (meters == 0) 92f else 44f, if (meters == 0) 84f else 62f, INK, CENTER, w)
        val high = if (meters == 1) 42f else 28f
        val step = high + if (meters == 1) 0f else 36f
        for (i in 0 until meters) {
            val meter = if (i == 0) panel.firstMeter else panel.secondMeter
            val level = meter and 0xffff
            val danger = when (meter ushr 16) { 1 -> 1000 - level; 4 -> abs(level - 500) * 2; else -> level }
            val row = y + (if (clocked) 58f else 24f) + i * step
            bar(x, row, w, level, danger.coerceAtMost(999), high = high)
            val name = panel.meterName(i)
            if (name.isNotEmpty()) write(name, x + w / 2, row + high + 32f, 36f, INK, CENTER, w)
        }
    }

    // ---- The map -------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = Driver3Frame(v)
        val x0 = left
        val y0 = top
        val w = split - left
        val h = bottom - top
        val city = CITIES.getOrNull(panel.scene - 1)
        val there = v.shows(MAP) && city != null
        // Units of the drawing to a decimetre.
        val whole = if (city == null) 1f else min(w / 2 / (city.wide + MARGIN), h / 2 / (city.high + MARGIN))
        val k = if (near) min(w, h) / 2 / NEAR else whole
        // The whole city stands still. What is near him turns like the game's small map.
        val cx = x0 + w / 2
        val cy = y0 + h / 2
        val view = if (near) MapView(cx, cy, panel.east.toFloat(), panel.north.toFloat(), k, turn.degrees) else MapView(cx, cy, 0f, 0f, k, 0f)
        canvas.save()
        canvas.clipRect(x0, y0, x0 + w, y0 + h)
        box(x0, y0, w, h, NOWHERE, 0f)
        rotated(view.turn, view.x, view.y) {
            if (there) picture("land", view.x - (LAND + view.east) * k, view.y - (LAND - view.north) * k, LAND * 2 * k, LAND * 2 * k)
            if (!there || !pictures.streets(canvas, view.x, view.y, hypot(w, h) / 2 + 2, view.east.toInt(), view.north.toInt(), k, 30f)) {
                for (i in -8..8) {
                    line(view.x + i * 90f, y0, view.x + i * 90f, y0 + h, Pen.RULE)
                    line(x0, view.y + i * 90f, x0 + w, view.y + i * 90f, Pen.RULE)
                }
            }
        }
        if (there) {
            signs(view, x0, w, h)
            val px = view.across(panel.east, panel.north)
            val py = view.down(panel.east, panel.north)
            for (i in panel.nearby.coerceIn(0, MARKS) - 1 downTo 0) {
                val kind = panel.markKind(i)
                val turned = panel.markTurn(i)
                val mx = view.across(panel.markEast(i), panel.markNorth(i))
                val my = view.down(panel.markEast(i), panel.markNorth(i))
                if (kind == GOAL) goal(px, py, mx, my, k) else police(mx, my, turned + view.turn, kind == CHASING)
            }
            if (near) northAtEdge(view, w, h, below = 40f)
            player(px, py, panel.facing + view.turn)
        }
        canvas.restore()
        // The frame of the game's small map is red and blue in turns while the police are after him.
        if (panel.chase != 0) {
            for ((i, color) in intArrayOf(SIREN_RED, SIREN_BLUE).withIndex()) {
                val side = x0 + w / 2 * i
                box(side, y0, w / 2, 12f, color, 0f)
                box(side, y0 + h - 12f, w / 2, 12f, color, 0f)
                box(if (i == 0) x0 else x0 + w - 12f, y0, 12f, h, color, 0f)
            }
        }
        if (there) {
            onTap(x0, y0, w, h) { near = !near }
            val hint = I18n.get("secondScreen.gauges.tapZoom")
            label(hint, x0 + 24f, y0 + h - 24f, 28f, INK, bold = true, width = w - 60f)
        }
    }

    /**
     * The marks of the places to save at, and the names of the districts on top of them. On the whole city a name keeps clear of the edges.
     * Near him the names belong to the ground and turn with it, as they do in the game.
     */
    private fun Pen.signs(view: MapView, x0: Float, w: Float, h: Float) {
        val signs = pictures.numbers("signs") ?: return
        for (at in 0..signs.size - SIGN step SIGN) {
            if (signs[at] != 1f) continue
            val sx = view.across(signs[at + 1], signs[at + 2])
            val sy = view.down(signs[at + 1], signs[at + 2])
            if (!picture("safehouse", sx - 24f, sy - 24f, 48f, 48f)) disc(sx, sy, 18f, RED)
        }
        val far = if (near) hypot(w, h) else 0f
        rotated(view.turn, view.x, view.y) {
            for (place in places(signs, view.x - view.east * view.k, view.y + view.north * view.k, view.k, x0 - far, w + far * 2)) {
                val at = place.sign
                for ((dx, dy, color) in SHADOWED) {
                    pictures.part(
                        canvas, "names", signs[at + 5].toInt(), signs[at + 6].toInt(), signs[at + 7].toInt(), signs[at + 8].toInt(),
                        place.left + dx, place.top + dy, place.right - place.left, place.bottom - place.top, color,
                    )
                }
            }
        }
    }

    /** The game points at the goal with a beam of light, and marks it green. */
    private fun Pen.goal(px: Float, py: Float, mx: Float, my: Float, k: Float) {
        val dx = mx - px
        val dy = my - py
        val length = hypot(dx, dy)
        if (length > 1f) {
            val wide = min(length * .2f, 750f * k).coerceAtLeast(min(length, 250f * k))
            path.rewind()
            path.moveTo(mx, my)
            path.lineTo(px - dy / length * wide, py + dx / length * wide)
            path.lineTo(px + dy / length * wide, py - dx / length * wide)
            path.close()
            fill(BEAM)
            canvas.drawPath(path, paint)
        }
        if (!picture("goal", mx - 26f, my - 26f, 52f, 52f)) {
            disc(mx, my, 22f, Pen.BLACK)
            disc(mx, my, 15f, GOAL_GREEN)
        }
    }

    /** What a police car sees, as the game has it on its map. */
    private fun Pen.police(x: Float, y: Float, turned: Float, chasing: Boolean) {
        rotated(turned, x, y) {
            if (!picture(if (chasing) "chaser" else "police", x - 64f, y - 62f, 128f, 64f)) {
                path.rewind()
                path.moveTo(x, y)
                path.lineTo(x - 44f, y - 48f)
                path.lineTo(x + 44f, y - 48f)
                path.close()
                fill(0x80ffffff.toInt())
                canvas.drawPath(path, paint)
            }
        }
        disc(x, y, 11f, Pen.BLACK)
        disc(x, y, 7f, INK)
    }

    private fun Pen.player(x: Float, y: Float, facing: Float) = rotated(facing, x, y) {
        for ((size, color) in ARROWS) {
            path.rewind()
            path.moveTo(x, y - 30f - size * 1.8f)
            path.lineTo(x + 21f + size, y + 22f + size)
            path.lineTo(x, y + 11f + size * .4f)
            path.lineTo(x - 21f - size, y + 22f + size)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    /** Half the size of a city's streets, in decimetres. */
    private class City(val wide: Float, val high: Float)

    internal companion object {
        const val YELLOW = 0xffe6c31c.toInt()
        const val STRIP = 0xff000000.toInt()
        const val EMPTY = 0xff1c1216.toInt()
        const val GREEN = 0xff7eab44.toInt()
        const val RED = 0xffad4b43.toInt()
        const val FLASH = 0xffff0000.toInt()
        const val NOWHERE = 0xff3890b2.toInt()
        const val BEAM = 0x80fae6a0.toInt()
        const val GOAL_GREEN = 0xff00f060.toInt()
        const val SIREN_RED = 0xffe02020.toInt()
        const val SIREN_BLUE = 0xff3060f0.toInt()

        /** Where the map ends and the strip begins. */
        const val SPLIT = 810f

        /** Decimetres from the middle of the map to its nearer edge, when it shows what is near him. */
        const val NEAR = 3500f

        /** Half the size of the picture of the land around a city, in decimetres. */
        const val LAND = 51200f

        /** Around a city's streets, in decimetres. */
        const val MARGIN = 2500f
        private val CITIES = listOf(City(26000f, 24400f), City(32400f, 13900f), City(24100f, 21500f))

        /** The width of an icon in its picture. */
        const val ICON = 42

        /** The danger, of 1000, from which a bar flashes in the game. */
        const val ALARM = 1000

        /** Up to there the police do not mind. */
        const val FELONY_MARK = .2f

        val ICONS = setOf("health", "felony", "damage")
        val ARROWS = arrayOf(7f to Pen.BLACK, 0f to INK)
        val SHADOWED = listOf(Triple(2f, 2f, Pen.BLACK), Triple(-1f, -1f, Pen.BLACK), Triple(0f, 0f, 0))

        val LETTERS = Sheet(
            "letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.,/%-'!?&()+abcdefghijklmnopqrstuvwxyz", columns = 75, width = 38, height = 40,
            shaped = true, gap = 1, space = 10,
        )

        /** In the pixels of the letters: how high a capital is, and where it stands. */
        const val CAPITAL = 20f
        const val BASELINE = 23f

        /** The bits of [Field.Shown]: GamePanels::DriverDisplay. */
        const val HEALTH = 1
        const val FELONY = 2
        const val DAMAGE = 4
        const val CLOCK = 8
        const val MAP = 16

        /** GamePanels::DriverMark. */
        const val GOAL = 0
        const val CHASING = 2
        const val MARKS = Driver3Frame.MARKS
        const val METERS = 2

        /** The numbers of a row of the picture "signs". */
        const val SIGN = 9

        /** The picture for each of the game's kinds of weapons, from 1, how much wider than high it is by its name, and what it shows. */
        const val FIRST_WEAPON = 6
        val WEAPON_PICTURE = intArrayOf(6, 6, 7, 8, 10, 14, 9, 13, 12, 11)
        val WEAPON_HEIGHT = floatArrayOf(64f, 64f, 64f, 64f, 64f, 32f, 32f, 64f, 32f)
        val WEAPONS = listOf("PISTOL", "PISTOL", "SILENCED PISTOL", "SMG", "SMG", "GRENADE LAUNCHER", "RIFLE", "SMG", "SHOTGUN")

        /** Where a name goes on the page. [sign] is where its numbers begin. */
        class Place(val sign: Int, val left: Float, val top: Float, val right: Float, val bottom: Float)

        /**
         * The map has the names small, so they are drawn at a size of their own, inside of [w] from [x0] on, and a little away from their
         * place where they would meet. One that does not fit in at all shows only on the larger map.
         */
        fun places(signs: FloatArray, x: Float, y: Float, k: Float, x0: Float, w: Float): List<Place> {
            val taken = ArrayList<Place>()
            for (at in 0..signs.size - SIGN step SIGN) {
                if (signs[at] == 1f) continue
                val size = (signs[at + 4] * k).coerceIn(28f, 44f)
                val long = size * (signs[at + 7] - signs[at + 5]) / (signs[at + 8] - signs[at + 6]).coerceAtLeast(1f)
                val sx = x + signs[at + 1] * k
                if (sx + long / 2 < x0 || sx - long / 2 > x0 + w) continue
                val left = (sx - long / 2).coerceIn(x0 + 18f, max(x0 + 18f, x0 + w - long - 18f))
                val middle = y - signs[at + 2] * k - size / 2
                fun free(top: Float) = taken.none { left < it.right && left + long > it.left && top < it.bottom && top + size > it.top }
                val top = (0..7).firstNotNullOfOrNull { step -> listOf(middle + step * 4f, middle - step * 4f).firstOrNull(::free) } ?: continue
                taken += Place(at, left, top, left + long, top + size)
            }
            return taken
        }

        fun GamePanelFrame.shows(bit: Int): Boolean = Driver3Frame(this).shown and bit != 0

        fun time(hundredths: Int): String {
            val t = abs(hundredths)
            return (if (hundredths < 0) "-" else "") + "%02d:%02d.%02d".format(Locale.ROOT, t / 6000, t / 100 % 60, t % 100)
        }

        /** A colour between two others. */
        fun between(from: Int, to: Int, part: Float): Int {
            val p = part.coerceIn(0f, 1f)
            fun channel(shift: Int) = ((from ushr shift and 255) * (1 - p) + (to ushr shift and 255) * p).toInt() shl shift
            return 0xff000000.toInt() or channel(16) or channel(8) or channel(0)
        }
    }
}
