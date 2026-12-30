// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * The Need for Speed games: the whole city with what the game marks on its small map, the dial, and below it the race, or
 * outside of one the money and what the marks mean.
 */
internal class NeedForSpeedGauges(private val game: PanelGame) : GameGauges() {
    private class Look(val ground: Int, val face: Int, val sea: Int, val accent: Int)

    private val wanted = game !in setOf(PanelGame.Underground2, PanelGame.Underground2Europe)
    private val look = if (wanted) Look(0xff100d0a.toInt(), 0xff29211a.toInt(), 0xff292929.toInt(), 0xffffa51f.toInt())
        else Look(0xff0a0e0c.toInt(), 0xff1c2621.toInt(), 0xff15303d.toInt(), 0xffb4e655.toInt())

    private val roads = object : RoadMap(look.accent) {
        // Underground 2 lets a mark wait at the edge of its map, and Most Wanted only the goal.
        override fun waits(sign: RoadSign) = !wanted || sign.goal
    }

    /** How much of the map's width is on the page, in the city and in a race whose map has no course. */
    private var zoom = 0

    override fun draws(pictures: Pictures): Set<Item> =
        setOfNotNull(Item.Map.takeIf { "city" in pictures }, Item.Speed, Item.Rank, Item.Lap, Item.Times) +
            if (wanted) setOf(Item.Heat, Item.Wanted) else setOf(Item.Money)

    override val bar = BarColours(look.ground, INK, look.accent)

    override fun Pen.ground() = canvas.drawColor(look.ground)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = NeedForSpeedFrame(v)
        if (withoutMap(v)) return drag(v)
        map(v)
        if (panel.scene != 0) onTap(left, top, LEFT + MAP_WIDTH - left, bottom - top) { if (roads.hasCourse) roads.turn() else zoom = (zoom + 1) % SPANS.size }
        enlarged(pick(1f, 1.1f), DIAL_X, DIAL_Y, toY = pick(DIAL_Y, 144f)) { dial(v) }
        when {
            panel.shown != 0 -> race(v)
            panel.chase != 0 -> chase(v, below)
            else -> city(v)
        }
    }

    // ---- The map -----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = NeedForSpeedFrame(v)
        box(LEFT, upper, MAP_WIDTH, mapHeight, if (panel.scene == 0) look.ground else look.sea, 24f)
        val middleX = LEFT + MAP_WIDTH / 2
        val middleY = upper + mapHeight / 2
        if (panel.scene == 0) {
            label("NO MAP HERE", middleX, middleY + 12f, 34f, DIM, CENTER, bold = true)
            heat(v, HEAT_X)
            return
        }
        val signs = List(panel.nearby) { RoadSign(v, it) }
        with(roads) {
            findCourse(pictures)
            if (hasCourse) views(v, signs, LEFT, upper, MAP_WIDTH, mapHeight, mapHeight / SPANS[0])
            else map(v, signs, LEFT, upper, MAP_WIDTH, mapHeight, mapHeight / SPANS[zoom], pick(1f, 1.25f), pick(1f, 1.2f))
        }
        signs.find { it.goal }?.let {
            val goal = "TO: " + it.kind.label
            enlarged(pick(1f, 1.3f), LEFT + 16f, upper + 16f) {
                label(goal, LEFT + 34f, upper + 53f, 30f, GOAL, bold = true) // to know its width
                box(LEFT + 16f, upper + 16f, paint.measureText(goal) + 36f, 54f, 0xd00d1210.toInt(), 14f)
                label(goal, LEFT + 34f, upper + 53f, 30f, GOAL, bold = true)
            }
        }
        heat(v, HEAT_X)
        // On a plate, as the streets below it can be as bright as the letters.
        val hint = I18n.get("secondScreen.gauges.tapZoom")
        fun hint() = label(hint, LEFT + 28f, upper + mapHeight - 28f, pick(24f, 30f), DIM, bold = true, width = pick(300f, 400f))
        hint() // to know its width
        box(LEFT + 16f, upper + mapHeight - pick(60f, 66f), paint.measureText(hint) + 24f, pick(44f, 50f), 0xd00d1210.toInt(), 14f)
        hint()
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    /** Draws a part of a circle around the dial's middle, from one part of the scale to another. */
    private fun Pen.arc(radius: Float, from: Float, to: Float, color: Int, width: Float) {
        if (to <= from) return
        val steps = ((to - from) * 60).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val at = from + (to - from) * i / steps
            if (i == 0) path.moveTo(dialX(at, radius), dialY(at, radius)) else path.lineTo(dialX(at, radius), dialY(at, radius))
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    private fun Pen.dial(v: GamePanelFrame, alone: Boolean = false) {
        val panel = NeedForSpeedFrame(v)
        val end = panel.dialEnd.coerceAtLeast(1000).toFloat()
        val revs = (panel.revs / end).coerceIn(0f, 1f)
        val red = (panel.redLine / end).coerceIn(0f, 1f)
        val over = revs >= red
        arc(SCALE, 0f, 1f, look.face, 34f)
        arc(SCALE, red, 1f, DARK_RED, 34f)
        arc(SCALE, 0f, revs, if (over) RED else look.accent, 34f)
        for (i in 0..(end / 500).toInt()) {
            val at = i * 500 / end
            val whole = i % 2 == 0
            val color = if (at >= red) RED else INK
            line(dialX(at, SCALE - 17), dialY(at, SCALE - 17), dialX(at, SCALE + if (whole) 17 else 0), dialY(at, SCALE + if (whole) 17 else 0),
                if (whole) color else DIM, if (whole) 5f else 3f)
            if (whole) label("${i / 2}", dialX(at, SCALE - 45), dialY(at, SCALE - 45) + 13f, 36f, color, CENTER, bold = true)
        }
        val unit = if (panel.miles != 0) "MPH" else "KM/H"
        if (alone) {
            // A drag is about shifting, so the gear is as large as the speed.
            box(DIAL_X - 122f, DIAL_Y - 54f, 80f, 112f, look.face, 12f)
            label(gear(panel.gear), DIAL_X - 82f, DIAL_Y + 38f, 104f, if (over) RED else look.accent, CENTER, bold = true)
            label("GEAR", DIAL_X - 82f, DIAL_Y + 82f, 18f, DIM, CENTER, bold = true)
            label("${panel.speed}", DIAL_X + 44f, DIAL_Y + 38f, 104f, INK, CENTER, bold = true, width = 158f)
            label(unit, DIAL_X + 44f, DIAL_Y + 82f, 18f, DIM, CENTER, bold = true)
        } else {
            label(gear(panel.gear), DIAL_X, DIAL_Y - 24f, 74f, if (over) RED else look.accent, CENTER, bold = true)
            label("${panel.speed}", DIAL_X, DIAL_Y + 82f, 118f, INK, CENTER, bold = true, width = 210f)
            label(unit, DIAL_X, DIAL_Y + 122f, 30f, DIM, CENTER, bold = true)
        }

        // What is written below the ends of the scale. In a high page it is larger and as wide as the column.
        val narrow = high && !alone
        val ends = if (narrow) 230f else 252f
        val under = DIAL_Y + if (narrow) 187f else 170f
        if (wanted && panel.slowMotion >= 0) {
            // As in the game, each has a side of the dial.
            arc(BOTTLE, 0f, .47f, look.face, 14f)
            arc(BOTTLE, 0f, .47f * panel.slowMotion / 1000f, ORANGE, 14f)
            arc(BOTTLE, .53f, 1f, look.face, 14f)
            if (panel.nitrous > 0) arc(BOTTLE, 1 - .47f * panel.nitrous / 1000f, 1f, GREEN, 14f)
            label("SLOW", DIAL_X - ends, under, pick(25f, 28f), ORANGE, bold = true)
            label("N2O", DIAL_X + ends, under, pick(25f, 30f), if (panel.nitrous > 0) GREEN else DIM, RIGHT, bold = true)
        } else if (panel.nitrous >= 0) {
            // A second bottle fills the same arc again, in another colour.
            val full = panel.nitrous / 1000f
            arc(BOTTLE, 0f, 1f, look.face, 14f)
            arc(BOTTLE, 0f, min(full, 1f), GOAL, 14f)
            arc(BOTTLE, 0f, full - 1, GOLD, 14f)
            label("N2O", DIAL_X + ends, under, pick(25f, 30f), if (full > 0) GOAL else DIM, RIGHT, bold = true)
        }
        if (panel.turbo != 0) {
            val boost = (panel.boost / 1000f).coerceIn(-1f, 1f) * TURBO_WIDTH / 2
            box(DIAL_X - TURBO_WIDTH / 2, DIAL_Y + 154f, TURBO_WIDTH, 14f, look.face, 5f)
            box(DIAL_X + min(boost, 0f), DIAL_Y + 154f, abs(boost), 14f, if (boost < 0) DIM else GOLD, 3f)
            line(DIAL_X, DIAL_Y + 150f, DIAL_X, DIAL_Y + 172f, INK, 3f)
            if (!wanted) label("TURBO", DIAL_X - ends, under, pick(23f, 26f), DIM, bold = true)
        }
    }

    // ---- What is below it --------------------------------------------------------------------------------------------

    private fun Pen.city(v: GamePanelFrame) {
        val panel = NeedForSpeedFrame(v)
        var top = below
        if (panel.money >= 0) {
            box(INSTRUMENTS, top, WIDTH, pick(84f, 110f), look.face, 18f)
            label("BANK", INSTRUMENTS + 24f, top + pick(55f, 70f), pick(34f, 42f), DIM, bold = true)
            label(money(panel.money), INSTRUMENTS + WIDTH - 24f, top + pick(62f, 82f), pick(60f, 78f), GOLD, RIGHT, bold = true, width = 330f)
            top += pick(104f, 126f)
        }
        val kinds = List(panel.nearby) { RoadSign(v, it) }.distinctBy { it.kind }.sortedBy { it.kind }
        if (kinds.isEmpty()) return
        // In a high page there is the room for one column as long as there are not many.
        val columns = if (high && kinds.size <= 8) 1 else 2
        val rows = (kinds.size + columns - 1) / columns
        val height = min((lower - top) / rows, pick(60f, 88f))
        val size = if (columns == 1) min(height * .62f, 44f) else 26f
        val room = WIDTH / columns - 56f
        kinds.forEachIndexed { i, sign ->
            val x = INSTRUMENTS + i / rows * (WIDTH / 2 + 6f)
            val y = top + i % rows * height + height / 2
            enlarged(size / 26f, x + 20f, y) { with(roads) { symbol(sign.kind, false, sign.color, x + 20f, y, 13f) } }
            val name = sign.kind.label
            val left = x + 20f + size
            val cut = if (columns == 2 && name.length > 14) name.lastIndexOf(' ') else -1
            if (cut < 0) {
                label(name, left, y + pick(9f, size * .35f), size, INK, bold = true, width = room)
            } else {
                label(name.take(cut), left, y - 3f, 23f, INK, bold = true, width = room)
                label(name.drop(cut + 1), left, y + 20f, 23f, INK, bold = true, width = room)
            }
        }
    }

    /** A drag: the dial in the middle, what the race says around it. */
    private fun Pen.drag(v: GamePanelFrame) {
        val panel = NeedForSpeedFrame(v)
        // Larger about the point from which that also brings it to the middle.
        val times = pick(1.6f, 2f)
        enlarged(times, (times * DIAL_X - MIDDLE) / (times - 1), (times * DIAL_Y - pick(412f, 515f)) / (times - 1)) { dial(v, alone = true) }

        var left = upper
        var right = upper
        val h = pick(124f, 152f)
        fun corner(name: String, value: String, of: String = "", onLeft: Boolean = true) {
            val x = if (onLeft) LEFT else 2 * MIDDLE - LEFT - CORNER
            val y = if (onLeft) left else right
            box(x, y, CORNER, h, look.face, 18f)
            label(name, x + 18f, y + pick(32f, 40f), pick(22f, 30f), DIM, bold = true)
            label(of, x + CORNER - 18f, y + h - 20f, pick(40f, 46f), DIM, RIGHT, bold = true)
            val used = 18f + if (of.isEmpty()) 0f else paint.measureText(of)
            label(value, x + CORNER - used, y + h - 20f, pick(72f, 92f), INK, RIGHT, bold = true, width = CORNER - used - 14f)
            if (onLeft) left += h + 16f else right += h + 16f
        }
        if (RaceText.shows(v, RaceText.RANK)) corner("POSITION", "${panel.rank}", " / ${panel.cars}")
        if (RaceText.shows(v, RaceText.LAP)) corner("LAP", "${panel.lap}", " / ${panel.laps}")
        if (panel.gates > 0) corner("TOLLBOOTH", "${panel.gate}", " / ${panel.gates}")
        corner("TIME", time(panel.lapTime), onLeft = false)
        if (RaceText.shows(v, RaceText.BEST)) corner("BEST", time(panel.bestLap), onLeft = false)
        // How far he has come is in the game's memory, but the game does not show it in a drag, so neither does the page.
        heat(v, 2 * MIDDLE - LEFT - 180f)
    }

    private fun Pen.race(v: GamePanelFrame) {
        val panel = NeedForSpeedFrame(v)
        val large = ArrayList<Triple<String, String, String>>()
        if (panel.gates > 0) large += Triple("TOLLBOOTH", "${panel.gate}", " / ${panel.gates}")
        if (RaceText.shows(v, RaceText.RANK)) large += Triple("POSITION", "${panel.rank}", " / ${panel.cars}")
        if (RaceText.shows(v, RaceText.LAP)) large += Triple("LAP", "${panel.lap}", " / ${panel.laps}")
        else if (panel.covered >= 0) large += Triple("COMPLETED", "${panel.covered}", " %")
        val width = (WIDTH + 14f) / large.size
        val h = pick(104f, 138f)
        large.forEachIndexed { i, (name, value, of) ->
            val x = INSTRUMENTS + i * width
            box(x, below, width - 14f, h, look.face, 18f)
            label(name, x + 18f, below + pick(30f, 38f), pick(22f, 28f), DIM, bold = true, width = width - 40f)
            label(of, x + width - 32f, below + h - pick(14f, 18f), pick(38f, 44f), DIM, RIGHT, bold = true)
            val used = 34f + paint.measureText(of)
            label(value, x + width - used, below + h - pick(14f, 18f), pick(68f, 90f), INK, RIGHT, bold = true, width = width - used - 10f)
        }
        val times = below + pick(154f, 200f)
        val size = pick(44f, 54f)
        label("TIME", INSTRUMENTS + 4f, times, pick(28f, 32f), DIM, bold = true)
        if (RaceText.shows(v, RaceText.BEST)) {
            label(time(panel.lapTime), INSTRUMENTS + pick(240f, 246f), times + 4f, size, INK, RIGHT, bold = true, width = 150f)
            label("BEST", INSTRUMENTS + 264f, times, pick(28f, 32f), DIM, bold = true)
            label(time(panel.bestLap), INSTRUMENTS + WIDTH - 4f, times + 4f, size, GOLD, RIGHT, bold = true, width = 150f)
        } else {
            label(time(panel.lapTime), INSTRUMENTS + WIDTH - 4f, times + 4f, size, INK, RIGHT, bold = true)
        }
        val top = times + pick(24f, 30f)
        if (panel.chase != 0) return chase(v, top)
        if (panel.board > 0) board(v, top)
    }

    private fun Pen.board(v: GamePanelFrame, top: Float) {
        val panel = NeedForSpeedFrame(v)
        val rows = panel.board
        val height = min((lower - top) / rows, pick(48f, 74f))
        val size = min(height * .68f, pick(32f, 44f))
        for (i in 0 until rows) {
            val racer = RoadRacer(v, i)
            val y = top + i * height
            if (racer.own) box(INSTRUMENTS, y + 2f, WIDTH, height - 4f, look.face, 10f)
            val color = if (racer.own) look.accent else INK
            label("${i + 1}", INSTRUMENTS + 28f, y + height / 2 + size * .36f, size, if (racer.own) look.accent else DIM, CENTER, bold = true)
            label(if (racer.own) "YOU" else racer.name, INSTRUMENTS + pick(60f, 64f), y + height / 2 + size * .36f, size, color, bold = true, width = 260f)
            val gap = racer.gap ?: continue
            if (!racer.own) {
                val behind = if (wanted) distance(gap, panel.miles != 0) else gap(gap)
                label(behind, INSTRUMENTS + WIDTH - 14f, y + height / 2 + size * .36f, size, if (gap < 0) ORANGE else DIM, RIGHT, bold = true)
            }
        }
    }

    /** The police are after him. The bar goes to one side while they close in, and to the other while he gets away. */
    private fun Pen.chase(v: GamePanelFrame, top: Float) {
        val panel = NeedForSpeedFrame(v)
        val cooldown = panel.chase == RoadChase.Cooldown.ordinal
        val middle = INSTRUMENTS + WIDTH / 2
        val bar = top + pick(40f, 46f)
        val thick = pick(26f, 32f)
        val words = top + pick(28f, 32f)
        val large = pick(30f, 33f)
        box(INSTRUMENTS, bar, WIDTH, thick, look.face, 8f)
        if (cooldown) {
            label("COOLDOWN", INSTRUMENTS, words, large, GOAL, bold = true)
            box(INSTRUMENTS, bar, WIDTH * panel.hidden / 1000f, thick, GOAL, 8f)
        } else {
            label("BUSTED", INSTRUMENTS, words, large, RED, bold = true)
            label("EVADE", INSTRUMENTS + WIDTH, words, large, GREEN, RIGHT, bold = true)
            val part = -panel.caught / 1000f * WIDTH / 2
            box(middle + min(part, 0f), bar, abs(part), thick, if (part < 0) RED else GREEN, 4f)
            line(middle, bar - 5f, middle, bar + thick + 5f, INK, 4f)
        }
        if (panel.backup > 0) {
            label("BACKUP " + time(panel.backup), middle + pick(0f, 10f), words - pick(2f, 0f), pick(26f, 32f), INK, CENTER, bold = true,
                width = pick(200f, 262f))
        }
        val values = listOf("TIME" to time(panel.chaseTime), "POLICE" to "${panel.police}", "WRECKED" to "${panel.wrecked}",
            "DAMAGED" to "${panel.damaged}", "COST" to money(panel.cost), "BOUNTY" to "%,d".format(Locale.US, panel.bounty))
        // In a high page a goal has two rows, because its text is larger there.
        val each = pick(1f, 1.5f)
        val height = min((lower - bar - 38f) / (3 + each * panel.milestones), pick(48f, 62f))
        val half = WIDTH / 2
        val under = bar + pick(34f, 38f)
        values.forEachIndexed { i, (name, value) ->
            val x = INSTRUMENTS + i % 2 * (half + 10f)
            val y = under + (i / 2 + 1) * height - height * .26f
            label(name, x + 4f, y, min(height * pick(.56f, .64f), pick(24f, 27f)), DIM, bold = true)
            val used = if (high) paint.measureText(name) + 22f else 120f
            label(value, x + half - 14f, y + 2f, min(height * .8f, pick(36f, 46f)), INK, RIGHT, bold = true, width = half - used)
        }
        for (i in 0 until panel.milestones) {
            val goal = RoadGoal(v, i)
            val y = bar + 38f + (3 + i * each) * height
            val h = height * each
            box(INSTRUMENTS, y, WIDTH, h - 5f, look.face, 8f)
            // The clock of an evasion runs down, all others up.
            val part = if (goal.done) 1f else goal.now.toFloat() / goal.goal.coerceAtLeast(1)
            box(INSTRUMENTS, y, WIDTH * part.coerceIn(0f, 1f), h - 5f, if (goal.done) 0xff4c5a2a.toInt() else 0xff5a4220.toInt(), 8f)
            val size = if (high) min(h * .38f, 32f) else min(h * .56f, 24f)
            label(goal.kind.label, INSTRUMENTS + 12f, y + h * pick(.62f, .4f), size, if (goal.done) GREEN else INK, bold = true, width = pick(250f, 480f))
            label(progress(goal), INSTRUMENTS + WIDTH - 12f, y + h * pick(.62f, .84f), size * pick(1f, 1.15f), if (goal.done) GREEN else INK, RIGHT, bold = true,
                width = pick(230f, 480f))
        }
    }

    /** How keen the police are on his car, with what is still missing for the next step. */
    private fun Pen.heat(v: GamePanelFrame, x: Float) {
        val panel = NeedForSpeedFrame(v)
        if (panel.heat == 0) return
        val y = upper + mapHeight - 82f
        enlarged(pick(1f, 1.3f), x + 180f, y + 66f) {
            box(x, y, 180f, 66f, 0xd00d1210.toInt(), 14f)
            label("HEAT", x + 14f, y + 36f, 26f, DIM, bold = true)
            label("x${panel.heat / 1000}", x + 166f, y + 40f, 38f, ORANGE, RIGHT, bold = true)
            box(x + 14f, y + 49f, 152f, 8f, look.face, 4f)
            box(x + 14f, y + 49f, 152f * (panel.heat % 1000) / 1000f, 8f, ORANGE, 4f)
        }
    }

    companion object {
        /** A race in which the game has no map, no table and no police for the page: a drag. */
        fun withoutMap(v: GamePanelFrame): Boolean =
            NeedForSpeedFrame(v).scene == 0 && NeedForSpeedFrame(v).shown != 0 && NeedForSpeedFrame(v).board == 0 && NeedForSpeedFrame(v).chase == 0

        /** How far he is and how far he has to get, as the game writes it. */
        fun progress(goal: RoadGoal): String {
            val write = { value: Int -> if (goal.kind.time) time(value) else "%,d".format(Locale.US, value) }
            return write(goal.now) + " / " + write(goal.goal)
        }

        fun money(dollars: Int): String = "$" + "%,d".format(Locale.US, dollars)

        /** As the game writes it, with a plus for those ahead. */
        fun distance(gap: Int, feet: Boolean): String = "${if (gap > 0) "-" else "+"}${abs(gap)} ${if (feet) "ft" else "m"}"

        /** Neutral stands between reverse, which is 0, and the first. */
        fun gear(gear: Int): String = if (gear < 0) "N" else RaceText.gear(gear)

        /** A time as the game writes it. */
        fun time(ms: Int): String = when {
            ms < 0 -> "--:--.--"
            ms < 60000 -> String.format(Locale.ROOT, "%d.%02d", ms / 1000, ms % 1000 / 10)
            else -> String.format(Locale.ROOT, "%d:%02d.%02d", ms / 60000, ms / 1000 % 60, ms % 1000 / 10)
        }

        fun gap(ms: Int): String =
            (if (ms < 0) "-" else "+") + String.format(Locale.ROOT, "%d.%02d", abs(ms) / 1000, abs(ms) % 1000 / 10)

        private fun dialX(at: Float, radius: Float) = DIAL_X + radius * cos((135 + 270 * at) * RADIAN)
        private fun dialY(at: Float, radius: Float) = DIAL_Y + radius * sin((135 + 270 * at) * RADIAN)
        private const val RADIAN = 0.017453292f

        private const val DIM = 0xff93a39a.toInt()
        private const val GOAL = RoadMap.GOAL
        private const val GOLD = 0xffffd35c.toInt()
        private const val ORANGE = 0xffffa050.toInt()
        private const val GREEN = 0xffa4dc3c.toInt()
        private const val RED = 0xffff4136.toInt()
        private const val DARK_RED = 0xff4d1a18.toInt()

        private const val LEFT = 24f
        private const val MAP_WIDTH = 700f
        private val Pen.mapHeight get() = pick(752f, 1004f)

        /** Where the page begins and ends, and where there is room below the dial. */
        private val Pen.upper get() = pick(24f, -102f)
        private val Pen.lower get() = upper + mapHeight
        private val Pen.below get() = pick(436f, 368f)

        /** How much of the map's height is on the page, in steps. */
        private val SPANS = floatArrayOf(.24f, .5f, 1f)

        private const val HEAT_X = LEFT + MAP_WIDTH - 196f
        private const val MIDDLE = 640f

        /** The width of the boxes in the corners of a drag. */
        private const val CORNER = 250f
        private const val INSTRUMENTS = 748f
        private const val WIDTH = 508f
        private const val DIAL_X = 1002f
        private const val DIAL_Y = 246f
        private const val SCALE = 190f
        private const val BOTTLE = 217f
        private const val TURBO_WIDTH = 220f

    }
}
