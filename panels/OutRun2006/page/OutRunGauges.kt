// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** One stage of a course, as OutRun2006.cpp packs it into a value. */
internal class OutRunStage(panel: OutRun2006Frame, index: Int) {
    val name = panel.stageName(index)
    val row = panel.row(index)
    val column = panel.column(index)
    val left = panel.nextLeft(index)
    val right = panel.nextRight(index)
    val passed = panel.passed(index)
}

/**
 * OutRun 2006: the road of the stage with the player on it, and beside it the time, what the drive is about, the course with its forks
 * and the dial, in the game's own letters.
 */
internal class OutRunGauges : GameGauges() {
    /** Whether the map shows what is near the player and not all of the stage. */
    private var near = false

    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Map, Item.Speed, Item.Rank, Item.Clock, Item.Times, Item.Score, Item.Crew)

    /** The road, and the passenger and the dial, which can be others in the next drive. In the order of the emulator's side. */
    override val ofScene: Int get() = (1 shl 1) or (1 shl 8) or (1 shl 9)
    override fun stays(name: String): Boolean = name != "road" && name != "dial" && name != "passengers"

    override val bar = BarColours(GROUND, TEXT, GOLD)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The light band behind the captions of the game's display.
        val h = bottom - top
        for (i in 0 until 6) box(left, top + h * i / 6, right - left, h / 6 + 1f, BANDS[i], 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val top = at(EDGE)
        val bottom = at(800f - EDGE)
        val panel = OutRun2006Frame(v)
        val stages = List(panel.laps.coerceIn(0, STAGES)) { OutRunStage(panel, it) }
        val courseTop = bottom - grow(194f, 266f)
        map(v, stages, top, courseTop - top - GAP)
        course(v, stages, courseTop, bottom)
        val time = grow(if (panel.event == TRIAL) 242f else 216f, 280f)
        counts(v, top, time)
        val dialTop = top + time + GAP
        dial(v, dialTop, bottom - TOTAL - GAP - dialTop)
        total(v, bottom - TOTAL)
    }

    // ---- Letters -----------------------------------------------------------------------------------------------------

    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) = box(x, y, w, h, PLATE, 18f)

    /** One of the game's words, so high. Returns how wide it is. */
    private fun Pen.word(word: Word, x: Float, y: Float, h: Float, align: Paint.Align = Paint.Align.LEFT): Float {
        val w = h * word.width / word.height
        val from = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
        val left = word.ordinal % WORD_COLUMNS * WORD_WIDTH
        val up = word.ordinal / WORD_COLUMNS * WORD_HEIGHT
        val drawn = pictures.part(canvas, "words", left * 2, up * 2, (left + word.width) * 2, (up + word.height) * 2, from, y, w, h)
        if (!drawn) label(word.text, x, y + h * .8f, h * .9f, GOLD, align, bold = true, width = w)
        return w
    }

    /** A number in the game's own colours. Returns how wide it is. */
    private fun Pen.number(
        font: RoadLettering, s: String, x: Float, y: Float, size: Float, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
    ): Float {
        val color = if (font.sheet.name in pictures) 0 else if (font === SMALL) TEXT else GOLD
        return write(font, s, x, y, size, color, align, width)
    }

    // ---- The road ----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame, stages: List<OutRunStage>, y: Float, h: Float) {
        val panel = OutRun2006Frame(v)
        plate(LEFT, y, MAP_WIDTH, h)
        val stage = stages.getOrNull(panel.room)
        if (stage != null) {
            stageName(stage.name, LEFT + 12f, y + 12f, HEAD)
            if (stages.size > 1) {
                // The game has these large numbers only up to five.
                val right = LEFT + MAP_WIDTH - 12f
                val lap = panel.lap
                val wide = if (lap in 1..5) word(Word.entries[Word.One.ordinal + lap - 1], right, y + 16f, 56f, RIGHT)
                else 8f + number(SMALL, "$lap", right, y + 60f, 42f, RIGHT)
                word(Word.Stage, right - wide, y + 16f, 56f, RIGHT)
            }
        }
        if (panel.scene == 0) return
        onTap(LEFT, y, MAP_WIDTH, h) { near = !near }
        val upper = y + HEAD + 24f
        if (!near && panel.choosing && stage != null && fork(stages, stage, upper, y + h - 54f)) {
            label(I18n.get("secondScreen.gauges.tapZoom"), LEFT + 26f, y + h - 18f, 32f, DIM)
            return
        }
        val road = pictures.numbers("road") ?: return
        if (road.size < 4) return
        val room = 54f
        val lower = y + h - 24f // with the line about the tap below
        val side = min(MAP_WIDTH - 2 * room, lower - upper - 2 * room)
        val k = if (near) side * 2.6f else side
        fun east(i: Int) = panel.east(i) / PLACE
        fun south(i: Int) = panel.south(i) / PLACE
        val middleX = LEFT + MAP_WIDTH / 2
        val middleY = (upper + lower) / 2
        fun part(own: Float, size: Float): Float {
            val half = size / 2 / k
            return if (!near || half >= .5f) .5f else own.coerceIn(half - room / k, 1 - half + room / k)
        }
        val x0 = middleX - part(east(0), MAP_WIDTH) * k
        val y0 = middleY - part(south(0), lower - upper) * k

        canvas.save()
        canvas.clipRect(LEFT + 4f, upper, LEFT + MAP_WIDTH - 4f, y + h - 4f)
        // Behind the end of a stage there are two ways, with a point outside of the map between them.
        val points = road.size / 2
        val between = (0 until points).firstOrNull { road[it * 2] < 0 } ?: points
        val ways = listOf(0 until between, between + 1 until points).filter { it.last > it.first }
        val step = if (near) 2 else 5
        fun x(i: Int) = x0 + road[i * 2] * k
        fun down(i: Int) = y0 + road[i * 2 + 1] * k
        val wide = if (near) 34f else 22f
        for ((color, width) in listOf(EDGE_COLOR to wide + 10f, ROAD to wide)) {
            path.rewind()
            for (way in ways) {
                path.moveTo(x(way.first), down(way.first))
                for (i in way.first + step until way.last step step) path.lineTo(x(i), down(i))
                path.lineTo(x(way.last), down(way.last))
            }
            stroke(color, width)
            paint.strokeJoin = Paint.Join.ROUND
            paint.strokeCap = Paint.Cap.BUTT
            canvas.drawPath(path, paint)
        }
        for (way in ways) {
            val last = way.last
            val before = max(last - 8, way.first)
            val long = hypot(x(last) - x(before), down(last) - down(before)).coerceAtLeast(.01f)
            val ahead = (x(last) - x(before)) / long
            val along = (down(last) - down(before)) / long
            // Where the road of a stage ends it goes left or right, or the goal is there.
            if (ways.size == 1 && stage != null && stage.left != stage.right && stage.left != NOTHING && stage.right != NOTHING) {
                for (turn in listOf(-.7f, .7f)) {
                    val toX = ahead * cos(turn) - along * sin(turn)
                    val toY = ahead * sin(turn) + along * cos(turn)
                    line(x(last), down(last), x(last) + toX * 34f, down(last) + toY * 34f, EDGE_COLOR, wide + 6f)
                    line(x(last), down(last), x(last) + toX * 32f, down(last) + toY * 32f, FORK, wide - 6f)
                }
            }
            line(x(last) - along * 22f, down(last) + ahead * 22f, x(last) + along * 22f, down(last) - ahead * 22f, GOLD, 8f)
        }

        for (i in CARS - 1 downTo 1) {
            if (panel.place(i) == -1) continue
            disc(x0 + east(i) * k, y0 + south(i) * k, 19f, EDGE_COLOR)
            disc(x0 + east(i) * k, y0 + south(i) * k, 14f, RED)
        }
        arrow(x0 + east(0) * k, y0 + south(0) * k, panel.facing.toFloat())
        canvas.restore()
        if (near) box(LEFT + 4f, y + h - 56f, 258f, 52f, PLATE, 0f) // the road can be there
        label(I18n.get("secondScreen.gauges.tapZoom"), LEFT + 26f, y + h - 18f, 32f, DIM)
    }

    private fun Pen.stageName(name: Int, x: Float, y: Float, h: Float): Boolean {
        if (name !in 0 until NAMES) return false
        val left = name % 3 * 252
        val top = name / 3 * 76
        return pictures.part(canvas, "names", left, top, left + 252, top + 76, x, y, h * 252 / 76, h)
    }

    /** Follow the links on the current course. In a five-stage drive the final column tells us the goal letter. */
    private fun goals(stages: List<OutRunStage>, i: Int, row: Int): Int {
        val s = stages.getOrNull(i) ?: return 0
        if (s.row != row || row >= WAY) return 0
        if (row == WAY - 1) return if (s.column < WAY && s.left == NOTHING && s.right == NOTHING) 1 shl s.column else 0
        val a = goals(stages, s.left, row + 1)
        val b = goals(stages, s.right, row + 1)
        return if (a == 0 || b == 0) 0 else a or b
    }

    /** A tap still brings up the live road, including nearby cars, while the exits are on display. */
    private fun Pen.fork(stages: List<OutRunStage>, stage: OutRunStage, top: Float, bottom: Float): Boolean {
        if (stage.left == stage.right) return false
        val left = goals(stages, stage.left, stage.row + 1)
        val right = goals(stages, stage.right, stage.row + 1)
        if (left == 0 || right == 0 || left == right) return false
        val middle = LEFT + MAP_WIDTH / 2
        val half = MAP_WIDTH / 2
        val h = bottom - top
        val sceneHeight = min(h * .25f, (half - 20f) * 80 / 130)
        val caption = top + sceneHeight + 8f
        val ends = caption + 192f
        val start = bottom - 32f
        val split = ends + (start - ends) * .56f
        for (side in listOf(-1, 1)) {
            val dest = stages[if (side < 0) stage.left else stage.right]
            val reachable = if (side < 0) left else right
            val x = middle + side * half / 2
            val image = dest.name
            val u = image % 5 * 130
            val v = image / 5 * 80
            val w = sceneHeight * 130 / 80
            val preview = image < NAMES && pictures.part(canvas, "destinations", u, v, u + 130, v + 80, x - w / 2, top, w, sceneHeight)
            val nameY = if (preview) caption else top + sceneHeight * .38f
            val nameHeight = 58f
            if (!stageName(image, x - nameHeight * 126 / 76, nameY, nameHeight)) {
                label(if (side < 0) "LEFT" else "RIGHT", x, nameY + 46f, 48f, TEXT, CENTER, bold = true)
            }
            val letters = (0 until WAY).filter { reachable and (1 shl it) != 0 }.joinToString(" ") { ('A' + it).toString() }
            write(CAPS, if (letters.length == 1) "GOAL" else "GOALS", x, nameY + nameHeight + 33f, 32f, DIM, CENTER)
            write(CAPS, letters, x, nameY + nameHeight + 76f, 44f, GOLD, CENTER, half - 38f)
        }
        for ((ink, width) in listOf(EDGE_COLOR to 45f, ROAD to 34f)) {
            path.rewind()
            for (side in listOf(-1, 1)) {
                path.moveTo(middle, start + 8f)
                path.lineTo(middle, split)
                path.cubicTo(middle, ends, middle + side * half * .38f, split, middle + side * half / 2, ends)
            }
            stroke(ink, width)
            paint.strokeCap = Paint.Cap.BUTT
            canvas.drawPath(path, paint)
        }
        for (side in listOf(-1, 1)) {
            val x = middle + side * half / 2
            rotated(side * 46f, x, ends) {
                path.rewind()
                path.moveTo(x, ends - 51f)
                path.lineTo(x - 33f, ends + 25f)
                path.lineTo(x, ends + 10f)
                path.lineTo(x + 33f, ends + 25f)
                path.close()
                stroke(EDGE_COLOR, 16f)
                paint.strokeJoin = Paint.Join.ROUND
                canvas.drawPath(path, paint)
                stroke(TEXT, 9f)
                paint.strokeJoin = Paint.Join.ROUND
                canvas.drawPath(path, paint)
                fill(if (side < 0) 0xff07952d.toInt() else 0xfff97400.toInt())
                canvas.drawPath(path, paint)
            }
        }
        arrow(middle, start, 0f)
        return true
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 34f)
        path.lineTo(x + 22f, y + 25f)
        path.lineTo(x, y + 12f)
        path.lineTo(x - 22f, y + 25f)
        path.close()
        stroke(EDGE_COLOR, 12f)
        paint.strokeJoin = Paint.Join.ROUND
        canvas.drawPath(path, paint)
        fill(GOLD)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    // ---- The numbers -------------------------------------------------------------------------------------------------

    private fun Pen.counts(v: GamePanelFrame, y: Float, h: Float) {
        val panel = OutRun2006Frame(v)
        val drives = panel.score >= 0 || panel.orbs >= 0 || panel.aim == FOR_PLACE || panel.event == TRIAL
        val w = if (drives) 424f else WIDTH
        val base = y + h - 24f
        val size = min(h * .84f, 196f)
        val timeBase = y + h / 2 + size * .36f + 12f
        plate(COLUMN, y, w, h)
        word(Word.Time, COLUMN + 18f, y + 6f, 48f)
        number(LARGE, "%02d".format(Locale.ROOT, panel.timeLeft.coerceIn(0, 999)), COLUMN + w / 2, timeBase, size, CENTER, width = w - 28f)
        if (!drives) return
        val x = COLUMN + w + GAP
        val room = WIDTH - w - GAP
        plate(x, y, room, h)
        when {
            panel.event == TRIAL -> times(v, y, y + h)
            panel.score >= 0 -> {
                word(Word.Score, x + 18f, y + 10f, 40f)
                if (panel.aimCount >= 0) {
                    // His own above, and the rival's below.
                    val hearts = panel.aim == FOR_HEARTS
                    val form = if (hearts) "%d" else "%07d"
                    if (hearts) word(Word.Heart, x + 18f, y + h * .5f - 22f, 50f)
                    number(SMALL, form.format(Locale.ROOT, panel.score), x + room - 16f, y + h * .5f + 24f, 46f, RIGHT, width = room - 28f)
                    word(Word.Rival, x + 6f, base - 32f, 46f)
                    number(SMALL, form.format(Locale.ROOT, panel.aimCount), x + room - 16f, base + 2f, 34f, RIGHT, width = room - 130f)
                    return
                }
                number(SMALL, "%07d".format(Locale.ROOT, panel.score), x + room / 2, y + h / 2 + 42f, 56f, CENTER, width = room - 28f)
            }
            panel.orbs >= 0 -> {
                passenger(panel.pilot, panel.orbs, x + 4f, y + h / 2 - 40f, 120f)
                word(Word.Hearts, x + 18f, y + 10f, 40f)
                number(LARGE, "${panel.orbs}", x + room - 16f, y + h / 2 + 56f, 100f, RIGHT, width = room - 140f)
            }
            else -> {
                word(Word.Position, x + 18f, y + 10f, 40f)
                val wide = number(LARGE, "${panel.rank}", x + 20f, base, 108f, width = 104f)
                val slash = x + wide + 34f
                line(slash, base + 2f, slash + 24f, base - 64f, TEXT, 8f)
                number(SMALL, "${panel.cars}", slash + 26f, base, 64f, width = 84f)
            }
        }
    }

    /** Who sits beside him, as a shape that turns from white over yellow to red from below, the more hearts he has. */
    private fun Pen.passenger(who: Int, hearts: Int, x: Float, y: Float, size: Float) {
        if (who !in 0..2) return
        val full = (hearts / 37).coerceIn(0, 99) / 99f
        val cell = 252
        for (i in 0 until STRIPS) {
            // The game moves a strip of colours four times as high as the shape behind it.
            val at = ((full * 3 + (i + .5f) / STRIPS) * 8).toInt() / 32f
            val color = when {
                at < .27f -> TEXT
                at < .5f -> mix(TEXT, YELLOW, (at - .27f) / .23f)
                at < .75f -> mix(YELLOW, PURE_RED, (at - .5f) / .25f)
                else -> PURE_RED
            }
            val part = cell / STRIPS
            pictures.part(
                canvas, "passengers", who * cell, i * part, (who + 1) * cell, (i + 1) * part, x, y + size * i / STRIPS, size, size / STRIPS, color,
            )
        }
    }

    private fun mix(from: Int, to: Int, part: Float): Int {
        fun byte(shift: Int) = ((from ushr shift and 255) * (1 - part) + (to ushr shift and 255) * part).toInt() shl shift
        return byte(16) or byte(8) or byte(0) or (255 shl 24)
    }

    private fun Pen.total(v: GamePanelFrame, y: Float) {
        plate(COLUMN, y, WIDTH, TOTAL)
        word(Word.TotalTime, COLUMN + 18f, y + 14f, 40f)
        number(SMALL, clock(OutRun2006Frame(v).lapTime), COLUMN + WIDTH - 18f, y + TOTAL - 20f, 44f, RIGHT, width = WIDTH - 230f)
    }

    // ---- The course --------------------------------------------------------------------------------------------------

    /** All stages from the left to the right, with those that he has been to, or in three lines when none of them has a fork. */
    private fun Pen.course(v: GamePanelFrame, stages: List<OutRunStage>, y: Float, end: Float) {
        val panel = OutRun2006Frame(v)
        plate(LEFT, y, MAP_WIDTH, end - y)
        if (panel.covered >= 0) {
            way(v, stages, y, end)
            return
        }
        if (stages.isEmpty()) return
        val won = if (panel.orbs >= 0) 44f else 0f
        val low = end - won
        // Stages that this course leaves out are in the first row, where only its start belongs.
        val course = stages.filterIndexed { i, s -> i == 0 || s.row > 0 }
        val here = stages.getOrNull(panel.room)
        val rows = course.maxOf { it.row } + 1
        val across = min(rows, 5)
        val folded = rows > 5
        val beside = if (folded) (rows + 4) / 5 else course.groupBy { it.row }.maxOf { it.value.size }
        val stepX = min((MAP_WIDTH - 80f) / (across - 1).coerceAtLeast(1), 110f)
        val stepY = min((low - y - 60f) / (beside - 1).coerceAtLeast(1), 62f)
        val middle = (y + low) / 2
        val from = LEFT + MAP_WIDTH / 2 - stepX * (across - 1) / 2
        fun x(s: OutRunStage) = from + stepX * if (!folded) s.row else if (s.row / 5 % 2 == 0) s.row % 5 else 4 - s.row % 5
        fun down(s: OutRunStage): Float {
            if (folded) return middle + (s.row / 5 - (beside - 1) / 2f) * stepY
            val others = course.count { it.row == s.row }
            return middle + (s.column - (others - 1) / 2f) * stepY
        }
        for (s in course) for (next in setOf(s.left, s.right)) stages.getOrNull(next)?.let {
            line(x(s), down(s), x(it), down(it), if (s.passed && it.passed) GOLD else FORK, if (s.passed && it.passed) 9f else 5f)
        }
        val size = min(19f, min(stepX, stepY) * .36f)
        for (s in course) {
            if (s === here) disc(x(s), down(s), size + 11f, TEXT)
            disc(x(s), down(s), size + 4f, EDGE_COLOR)
            disc(x(s), down(s), size, if (s === here) RED else if (s.passed) GOLD else FORK)
        }
        // What each stage brought, under its place on the way.
        if (won > 0) for (i in 0 until WAY) {
            val hearts = panel.won(i)
            if (hearts <= UNKNOWN) continue
            val cell = MAP_WIDTH / WAY
            label("$hearts", LEFT + cell * (i + .5f), end - 16f, 36f, if (hearts < 0) RED else GOLD, CENTER, bold = true, width = cell)
        }
    }

    /** How long he took for each stage, with the one that he drives now last. */
    private fun Pen.times(v: GamePanelFrame, y: Float, end: Float) {
        val right = COLUMN + WIDTH - 18f
        word(Word.LapTime, right, y + 12f, 40f, RIGHT)
        val step = min((end - y - 66f) / WAY, 48f)
        for (i in 0 until WAY) {
            val time = OutRun2006Frame(v).won(i)
            if (time < 0) continue
            val base = y + 58f + step * (i + .8f)
            label("${i + 1}", right - TIMES + 26f, base, 34f, GOLD, bold = true)
            number(SMALL, clock(time), right, base, 36f, RIGHT, width = TIMES - 60f)
        }
    }

    private fun clock(time: Int) = time.coerceIn(0, 5999999).let { "%d'%02d\"%03d".format(Locale.ROOT, it / 60000, it / 1000 % 60, it % 1000) }

    /** The way from the start to the goal with a mark for each stage, as in the game: the player in gold below it, the one to beat in red above. */
    private fun Pen.way(v: GamePanelFrame, stages: List<OutRunStage>, y: Float, end: Float) {
        val panel = OutRun2006Frame(v)
        val left = LEFT + 50f
        val long = MAP_WIDTH - 100f
        val middle = (y + end) / 2
        line(left, middle, left + long, middle, EDGE_COLOR, 16f)
        line(left, middle, left + long * panel.covered / 1000f, middle, GOLD, 10f)
        val parts = (stages.maxOfOrNull { it.row } ?: 0) + 1
        for (i in 0..parts) line(left + long * i / parts, middle - 20f, left + long * i / parts, middle + 20f, TEXT, 7f)
        fun mark(at: Int, side: Float, color: Int): Float {
            val x = left + long * at / 1000f
            path.rewind()
            path.moveTo(x, middle + side * 14f)
            path.lineTo(x - 20f, middle + side * 46f)
            path.lineTo(x + 20f, middle + side * 46f)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
            return x.coerceIn(left + 22f, left + long - 22f)
        }
        if (panel.foe >= 0) word(Word.Rival, mark(panel.foe, -1f, RED), middle - 90f, 44f, CENTER)
        word(Word.You, mark(panel.covered, 1f, GOLD), middle + 46f, 44f, CENTER)
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    /** The game's own dial for the car, with the speed beside it, in the slipstream's blue while he is in one, and the gears below. */
    private fun Pen.dial(v: GamePanelFrame, y: Float, h: Float) {
        val panel = OutRun2006Frame(v)
        plate(COLUMN, y, WIDTH, h)
        val gearHeight = grow(106f, 144f)
        val size = min(h - gearHeight - 34f, 318f)
        val middleX = COLUMN + 14f + size / 2
        val middleY = y + (h - gearHeight - 14f) / 2 + 2f
        disc(middleX, middleY, size / 2, EDGE_COLOR)
        // The ring takes up three quarters of the picture.
        val all = size * 1.26f
        picture("dial", middleX - all / 2, middleY - all / 2, all, all)
        // The game's needle turns from the lower end by so much.
        val angle = (16f + panel.revs * .02625f) * PI / 180
        fun x(r: Float) = middleX - sin(angle) * r * size
        fun down(r: Float) = middleY + cos(angle) * r * size
        line(x(-.09f), down(-.09f), x(.46f), down(.46f), EDGE_COLOR, 20f)
        line(x(-.09f), down(-.09f), x(.46f), down(.46f), TEXT, 11f)
        disc(middleX, middleY, 16f, TEXT)

        val right = COLUMN + WIDTH - 18f
        val room = right - middleX - size / 2 - 10f
        val digits = if (panel.turbo != 0) SLIPSTREAM else SPEED
        number(digits, "%03d".format(Locale.ROOT, panel.speed), right, middleY + 62f, 266f, RIGHT, room)
        word(if (panel.miles != 0) Word.Mph else Word.Kmh, right + 6f, middleY + 48f, 108f, RIGHT)

        // The gears that the car has, with the one in use in the game's yellow.
        val gears = panel.dialEnd.coerceIn(5, 6)
        val wide = (WIDTH - 28f) / gears
        val top = y + h - gearHeight - 14f
        for (i in 1..gears) {
            val left = COLUMN + 14f + (i - 1) * wide
            val uses = panel.gear == i
            val digit = if (uses) gearHeight else gearHeight * .52f
            box(left + 3f, top, wide - 6f, gearHeight, if (uses) GOLD else EDGE_COLOR, 10f)
            write(CAPS, "$i", left + wide / 2, top + gearHeight / 2 + digit * .36f, digit, if (uses) EDGE_COLOR else DIM, CENTER)
        }
    }

    /** The words that OutRun2006.cpp puts on one picture, in its order, with the size of each there. */
    private enum class Word(val text: String, val width: Int, val height: Int) {
        TotalTime("Total Time", 126, 26), Time("Time", 62, 26), Score("Score", 72, 26), Hearts("Hearts", 78, 26), Position("Position", 126, 26),
        Stage("Stage", 70, 38), One("1", 42, 38), Two("2", 42, 38), Three("3", 42, 38), Four("4", 42, 38), Five("5", 42, 38),
        Kmh("km/h", 34, 34), Mph("mph", 34, 34), Slipstream("Slipstream", 150, 38), Heart("", 64, 64), Rival("RIVAL", 50, 22), LapTime("Lap Time", 126, 26), You("YOU", 42, 24),
    }

    companion object {
        val CAPS = RoadLettering("caps", (' '..'_').joinToString(""), 16, 66, 78, top = 5, base = 61, gap = 3, space = 24)
        val LARGE = RoadLettering("large", "0123456789", 5, 174, 180, top = 24, base = 150, gap = -42, space = 60)
        val SPEED = RoadLettering("speed", "0123456789", 5, 136, 136, top = 14, base = 112, gap = -36, space = 40)
        val SLIPSTREAM = RoadLettering("slipstream", "0123456789", 5, 136, 136, top = 14, base = 112, gap = -36, space = 40)
        val SMALL = RoadLettering("small", "0123456789'\"", 6, 72, 72, top = 12, base = 58, gap = -4, space = 24)

        const val STAGES = OutRun2006Frame.STAGES
        const val CARS = OutRun2006Frame.CARS
        private const val NOTHING = 15
        private const val NAMES = 30
        private const val PLACE = 65535f
        private const val WORD_COLUMNS = 3
        private const val WORD_WIDTH = 150
        private const val WORD_HEIGHT = 64
        private const val STRIPS = 14
        private const val WAY = OutRun2006Frame.WAY
        private const val UNKNOWN = -1000000
        private const val TRIAL = 7
        private const val FOR_PLACE = 1
        private const val FOR_HEARTS = 3
        private const val PI = 3.1415927f

        private const val GROUND = 0xff123a86.toInt()
        private val BANDS = intArrayOf(
            0xff0e2f78.toInt(), 0xff10337c.toInt(), 0xff123a86.toInt(), 0xff154191.toInt(), 0xff18489b.toInt(), 0xff1b4fa5.toInt(),
        )
        private const val PLATE = 0xff0b2256.toInt()
        private const val EDGE_COLOR = 0xff050f2e.toInt()
        private const val ROAD = 0xffdfe5f0.toInt()
        private const val FORK = 0xff6f86bd.toInt()
        private const val TEXT = 0xffffffff.toInt()
        private const val DIM = 0xffa9b9de.toInt()
        private const val GOLD = 0xffffc531.toInt()
        private const val RED = 0xfff0302a.toInt()
        private const val YELLOW = 0xffffff00.toInt()
        private const val PURE_RED = 0xffff0000.toInt()

        private const val EDGE = 18f
        private const val GAP = 12f
        private const val LEFT = 20f
        private const val HEAD = 64f
        private const val TOTAL = 68f
        private const val TIMES = 262f // how wide the list of them is
        private const val MAP_WIDTH = 432f
        private const val COLUMN = LEFT + MAP_WIDTH + 14f
        private const val WIDTH = 1280f - 20f - COLUMN
    }
}
