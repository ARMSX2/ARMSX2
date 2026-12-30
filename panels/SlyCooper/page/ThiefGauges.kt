// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import kotlin.math.max
import kotlin.math.min

/**
 * Sly Cooper and the Thievius Raccoonus: the game's own map of the world he is in, which it has behind the select button, with
 * every level he has been to in its colours, what each still has to get, and the counters and moves. In the hideout, the maps
 * of all worlds.
 */
internal class ThiefGauges : GameGauges() {
    /** The maps. */
    override val ofScene: Int get() = MAPS_PART

    override fun stays(name: String): Boolean = OF_WORLD.none { name.startsWith(it) }

    /** The letters: among them are the coin, which each world has its own of, and the icons of what only one level counts. */
    override val changing: Int get() = LETTERS_PART

    override fun painted(v: GamePanelFrame): Int = SlyCooperFrame(v).scene * 16 + SlyCooperFrame(v).room + 1

    /** Whether the map takes all of the page. */
    private var large = false

    /** The world he looks at in the hideout, or 0 for all of them. */
    private var chosen = 0

    /** Whose colour the page has. */
    private var tint = 0

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val before = tint
        tint = shown(v)
        return tint != before
    }

    override fun reset() {
        large = false
        chosen = 0
    }

    /** The world that the page is about, or 0 in Paris and for all worlds. */
    private fun shown(v: GamePanelFrame): Int = if (SlyCooperFrame(v).scene == HIDEOUT) chosen else SlyCooperFrame(v).scene.coerceIn(0, WORLDS)

    /** The large map has no room for the counters, so the game shows them again. */
    override fun draws(pictures: Pictures): Set<Item> =
        if (large) emptySet() else setOf(Item.Health, Item.Goal, Item.Score, Item.Money, Item.Clock, Item.Foe)

    override val bar = BarColours(NIGHT, LIGHT, YELLOW)

    override fun Pen.ground() {
        canvas.drawColor(GROUNDS[tint])
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val world = shown(v)
        when {
            SlyCooperFrame(v).scene == HIDEOUT && world == 0 -> hideout(v)
            world == 0 -> paris(v)
            large -> largeMap(v, world)
            else -> world(v, world)
        }
    }

    // ---- The pages ----

    /** The map with the list of its levels beside it, and below them the counters and the moves. */
    private fun Pen.world(v: GamePanelFrame, world: Int) {
        val panel = SlyCooperFrame(v)
        // None is chosen where he cannot do any, such as in a car.
        val moves = panel.selected in MOVES.indices
        val rows = if (moves && high) 2 else 1
        val head = top + EDGE + HEAD + GAP
        val mapHigh = min(bottom - EDGE - rows * (STRIP + GAP) - head, MOST_MAP * 3 / 4)
        val mapWide = mapHigh * 4 / 3
        header(v, world)
        map(v, world, EDGE, head, mapWide, mapHigh, plates = false)
        onTap(EDGE, head, mapWide, mapHigh, holds = false) { if (panel.scene == HIDEOUT) chosen = 0 else large = true }
        val list = EDGE + mapWide + GAP
        levels(v, world, list, head, RIGHT_EDGE - list, mapHigh)

        // What height there is left goes to the strips.
        val strips = head + mapHigh + GAP
        val strip = (bottom - EDGE - strips - (rows - 1) * GAP) / rows
        val counters = if (moves && !high) list - GAP else RIGHT_EDGE
        panel(EDGE, strips, counters - EDGE, strip)
        counters(v, EDGE, strips, counters - EDGE, strip)
        if (moves && high) moves(v, EDGE, strips + strip + GAP, RIGHT_EDGE - EDGE, strip, 7)
        else if (moves) moves(v, list, strips, RIGHT_EDGE - list, strip, 4)
    }

    /** The map alone, as large as it can be, with the names on it. */
    private fun Pen.largeMap(v: GamePanelFrame, world: Int) {
        val wide = min(GamePanelFit.WIDTH - 2 * EDGE, (bottom - top - 2 * EDGE) * 4 / 3)
        val x = (GamePanelFit.WIDTH - wide) / 2
        val y = (top + bottom - wide * 3 / 4) / 2
        map(v, world, x, y, wide, wide * 3 / 4, plates = true)
        onTap(0f, top, GamePanelFit.WIDTH.toFloat(), bottom - top, holds = false) { large = false }
    }

    /** All worlds, each with its map and what he has there. */
    private fun Pen.hideout(v: GamePanelFrame) {
        words(name(Names.HIDEOUT) ?: "THE HIDEOUT", EDGE, top + EDGE, HEAD, LIGHT, 700f)
        percent(v)
        val head = top + EDGE + HEAD + GAP
        val high = (bottom - EDGE - head - GAP) / 2
        val wide = (RIGHT_EDGE - EDGE - 2 * GAP) / 3
        for (i in 0..WORLDS) {
            val x = EDGE + i % 3 * (wide + GAP)
            val y = head + i / 3 * (high + GAP)
            if (i == WORLDS) {
                panel(x, y, wide, high)
                val row = high / 2
                counter(Counter.Coins(v), v, x + PAD, y, wide - 2 * PAD, row)
                counter(Counter.Lives(v), v, x + PAD, y + row, wide - 2 * PAD, row)
            } else {
                card(v, i + 1, x, y, wide, high)
            }
        }
    }

    private fun Pen.card(v: GamePanelFrame, world: Int, x: Float, y: Float, w: Float, h: Float) {
        val state = World(v, world)
        if (!state.known) {
            // The game does not say which one it is.
            panel(x, y, w, h)
            val size = w * .3f
            picture("mask", x + (w - size) / 2, y + (h - size * MASK_SHAPE) / 2, size, size * MASK_SHAPE, 0x50ffffff)
            return
        }
        val mapHigh = min(w * 3 / 4, h - CARD_TEXT)
        panel(x, y, w, h)
        val mapWide = mapHigh * 4 / 3
        map(v, world, x + (w - mapWide) / 2, y, mapWide, mapHigh, plates = false, marks = false)
        val room = h - mapHigh
        val text = min(room * .44f, 48f)
        val start = y + mapHigh + (room - 2 * text) / 2
        words(name(world - 1) ?: "WORLD $world", x + PAD, start, text, LIGHT, w - 2 * PAD)
        totals(v, world, x + PAD, start + text, text * .95f)
        frame(x, y, w, h)
        onTap(x, y, w, h, holds = false) { chosen = world }
    }

    /** The first level has no map: the counters as large as they can be. */
    private fun Pen.paris(v: GamePanelFrame) {
        words(name(Names.PARIS) ?: "PARIS", EDGE, top + EDGE, HEAD, LIGHT, 700f)
        percent(v)
        val shown = shownCounters(v)
        val head = top + EDGE + HEAD + GAP
        val high = min((bottom - EDGE - head - (shown.size - 1) * GAP) / shown.size, 300f)
        val start = head + (bottom - EDGE - head - shown.size * high - (shown.size - 1) * GAP) / 2
        shown.forEachIndexed { i, counter ->
            val y = start + i * (high + GAP)
            panel(EDGE, y, RIGHT_EDGE - EDGE, high)
            counter(counter, v, EDGE + 60, y, RIGHT_EDGE - EDGE - 120, high, most = 200f)
        }
    }

    // ---- The parts of a page ----

    private fun Pen.header(v: GamePanelFrame, world: Int) {
        val y = top + EDGE
        words(name(world - 1) ?: "WORLD $world", EDGE, y, HEAD, LIGHT, 520f)
        totals(v, world, 580f, y + 2, HEAD - 4)
        percent(v)
    }

    /** How much of the game is done, as in the pause menu. */
    private fun Pen.percent(v: GamePanelFrame) {
        val text = "${SlyCooperFrame(v).progress}%"
        digits(text, RIGHT_EDGE - digitsWide(text, HEAD), top + EDGE, HEAD)
    }

    /** The keys, the vaults and the sprints of a world, and of how many. Nothing where a world has none. */
    private fun Pen.totals(v: GamePanelFrame, world: Int, x: Float, y: Float, size: Float) {
        val state = World(v, world)
        var at = x
        for (thing in Thing.entries) {
            val all = (0 until LEVELS).count { Level(v, world, it).has(thing) }
            if (all == 0) continue
            at = digits("${state.got(thing)}", at, y, size)
            // The game writes the second number smaller.
            at = digits("/$all", at, y, size * .62f, gold = true) + size * .1f
            val wide = size * thing.shape
            icon(thing, true, at, y, size)
            at += wide + size * .5f
        }
    }

    /**
     * A world's map in the game's pictures. With [marks] the levels that the game shows on it: the mask where he is, and for the others the
     * key they have or had. With [plates] all that is to get there.
     */
    private fun Pen.map(
        v: GamePanelFrame, world: Int, x: Float, y: Float, w: Float, h: Float, plates: Boolean, marks: Boolean = true,
    ) {
        box(x, y, w, h, DARK, 0f)
        val places = pictures.numbers("places$world")
        if (picture("world$world", x, y, w, h)) {
            box(x, y, w, h, SHADE, 0f)
            for (i in 0 until PARTS) {
                val lit = when (i) {
                    MIDDLE_BEHIND -> World(v, world).gate
                    VAN -> true
                    else -> Level(v, world, i).visited
                }
                if (!lit || places == null) continue
                val left = places[i * PLACE] / 1000 * w
                val up = places[i * PLACE + 1] / 1000 * h
                picture("part${world}_$i", x + left, y + up, places[i * PLACE + 2] / 1000 * w - left, places[i * PLACE + 3] / 1000 * h - up)
            }
        } else {
            words(name(world - 1) ?: "WORLD $world", x + PAD, y + h / 2 - HEAD / 2, HEAD, FAINT, w - 2 * PAD)
        }
        if (marks && places != null) {
            val here = if (SlyCooperFrame(v).scene == world) SlyCooperFrame(v).room else -1
            // The mask comes last, above all others.
            for (i in (0 until LEVELS).sortedBy { it == here }) {
                val level = Level(v, world, i)
                val px = x + places[i * PLACE + 4] / 1000 * w
                val py = y + places[i * PLACE + 5] / 1000 * h
                if (level.open || i == here) mark(level, i, world, px, py, i == here, plates, x, x + w)
            }
        }
        frame(x, y, w, h)
    }

    /** One level on the map, around a point. A name stays between [left] and [right]. */
    private fun Pen.mark(level: Level, number: Int, world: Int, x: Float, y: Float, here: Boolean, plate: Boolean, left: Float, right: Float) {
        val mask = if (plate) 124f else 92f
        if (here) {
            if (!picture("mask", x - mask / 2, y - mask * MASK_SHAPE / 2, mask, mask * MASK_SHAPE)) disc(x, y, 18f, YELLOW)
        }
        val things = Thing.entries.filter { level.has(it) }
        if (!plate) {
            if (!here && Thing.Key in things) icon(Thing.Key, level.got(Thing.Key), x - KEY_MARK * Thing.Key.shape / 2, y - KEY_MARK / 2, KEY_MARK)
            return
        }
        // Only the one where he is has its name here: the others' would hide the map, and the list has them.
        val name = if (here) name(WORLDS + (world - 1) * LEVELS + number) ?: "" else ""
        val best = if (level.got(Thing.Sprint) && level.best > 0) time(level.best) else ""
        val second = things.sumOf { (PLATE_ICON * it.shape + 6).toDouble() }.toFloat() + if (best.isEmpty()) 0f else digitsWide(best, PLATE_TIME) + 4
        val title = if (name.isEmpty()) 0f else PLATE_TEXT + 4
        val high = title + (if (things.isEmpty()) 0f else PLATE_ICON) + 12
        if (high <= 12) return
        val wide = max(wordsWide(name, PLATE_TEXT), second) + 20
        val from = (x - wide / 2).coerceIn(left + 8, max(left + 8, right - 8 - wide))
        val top = y + if (here) mask * MASK_SHAPE / 2 + 2 else -high / 2
        box(from, top, wide, high, PLATE, 8f)
        words(name, from + (wide - wordsWide(name, PLATE_TEXT)) / 2, top + 6, PLATE_TEXT, YELLOW)
        var at = from + (wide - second) / 2
        for (thing in things) {
            icon(thing, level.got(thing), at, top + title + 6, PLATE_ICON)
            at += PLATE_ICON * thing.shape + 6
        }
        if (best.isNotEmpty()) digits(best, at, top + title + 6 + (PLATE_ICON - PLATE_TIME) / 2, PLATE_TIME)
    }

    /** The levels that the game's map has now, with what is to get in each: in two lines while there are few. */
    private fun Pen.levels(v: GamePanelFrame, world: Int, x: Float, y: Float, w: Float, h: Float) {
        val panel = SlyCooperFrame(v)
        panel(x, y, w, h)
        val here = if (panel.scene == world) panel.room else -1
        val shown = (0 until LEVELS).filter { it == here || Level(v, world, it).open }
        val tall = shown.size <= LEVELS / 2
        val row = (h - 16) / if (tall) (LEVELS + 1) / 2 else LEVELS
        shown.forEachIndexed { line, i ->
            val level = Level(v, world, i)
            val at = y + 8 + line * row
            val icon = if (tall) row * .42f else min(row * .66f, 48f)
            val text = if (tall) row * .4f else min(row * .6f, 42f)
            val things = Thing.entries.filter { level.has(it) }
            val taken = things.sumOf { (icon * it.shape + 4).toDouble() }.toFloat()
            if (i == here) box(x + 4, at, w - 8, row, CHOSEN, 0f)
            val twice = tall && things.isNotEmpty()
            words(name(WORLDS + (world - 1) * LEVELS + i) ?: "LEVEL ${i + 1}", x + PAD, at + if (twice) row * .06f else (row - text) / 2, text,
                if (i == here) YELLOW else if (level.visited) LIGHT else FAINT, w - 2 * PAD - if (tall) 0f else taken + 12)
            var left = if (tall) x + PAD else x + w - PAD - taken
            val up = if (tall) at + row * .52f else at + (row - icon) / 2
            for (thing in things) {
                icon(thing, level.got(thing), left, up, icon)
                left += icon * thing.shape + if (tall) 14 else 4
            }
            if (tall && level.got(Thing.Sprint) && level.best > 0) digits(time(level.best), left, up + icon * .1f, icon * .8f)
        }
    }

    /** A number beside the game's icon for it. */
    private open class Counter(val icon: String, val shape: Float, val caption: String, val text: String, val rest: String = "") {
        class Coins(v: GamePanelFrame) : Counter("coin", 93f / 62, "COINS", "${SlyCooperFrame(v).money}")
        class Lives(v: GamePanelFrame) : Counter("sly", 92f / 62, "LIVES", "${SlyCooperFrame(v).lives}")
        class Bottles(v: GamePanelFrame) : Counter("bottle", 93f / 62, "CLUES", "${SlyCooperFrame(v).bottles}", "/${SlyCooperFrame(v).bottlesCap}")
        class Clock(tenths: Int) : Counter("own_T", 91f / 62, "TIME", if (tenths < 100) "${tenths / 10}.${tenths % 10}" else time(tenths))
        class Boss(val left: Int, lives: Int) : Counter("boss$lives", 1.3f, "BOSS", "")
        class Health(val left: Int, val of: Int) : Counter("own_s", 1f, "", "")
        class Own(sign: Int, value: Int, most: Int) : Counter("own_${sign.toChar()}", 1f, "", "$value", if (most > 0) "/$most" else "")
    }

    /** What the level counts, as the game does: some have no coins or no clues, and some have things of their own. */
    private fun shownCounters(v: GamePanelFrame): List<Counter> = buildList {
        val panel = SlyCooperFrame(v)
        if (panel.money >= 0) add(Counter.Coins(v))
        add(Counter.Lives(v))
        if (panel.bottlesCap > 0) add(Counter.Bottles(v))
        for (i in 0 until EXTRAS) {
            val sign = panel.extraSign(i)
            val value = panel.extraValue(i)
            val most = panel.extraMost(i)
            when (sign) {
                0 -> break
                CLOCK -> add(Counter.Clock(value))
                BOSS -> add(Counter.Boss(value, most))
                HEALTH -> add(Counter.Health(value, most))
                else -> add(Counter.Own(sign, value, most))
            }
        }
    }

    /** The counters side by side, each as wide as it needs to be and all of them as high. */
    private fun Pen.counters(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val shown = shownCounters(v)
        val room = w - 2 * PAD
        val all = { size: Float -> shown.sumOf { wide(it, size).toDouble() }.toFloat() }
        var size = min(h * .6f, 104f)
        size *= min(1f, (room - (shown.size - 1) * 2 * PAD) / all(size))
        val between = (room - all(size)) / shown.size
        var at = x + PAD + between / 2
        for (counter in shown) {
            draw(counter, v, at, y + (h - size) / 2, size)
            at += wide(counter, size) + between
        }
    }

    /** One of them in the middle of a box. */
    private fun Pen.counter(counter: Counter, v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, most: Float = 104f) {
        var size = min(h * .6f, most)
        size *= min(1f, w / wide(counter, size))
        draw(counter, v, x + (w - wide(counter, size)) / 2, y + (h - size) / 2, size)
    }

    private fun Pen.iconWide(counter: Counter, size: Float): Float = size * (pictures.widthOf(counter.icon)?.let { it / ICON_HIGH } ?: counter.shape)

    private fun Pen.wide(counter: Counter, size: Float): Float = iconWide(counter, size) + size * .1f + when (counter) {
        is Counter.Boss -> size * BAR
        is Counter.Health -> counter.of * size * PART
        is Counter.Lives -> digitsWide(counter.text, size) + size * .95f
        else -> digitsWide(counter.text, size) + digitsWide(counter.rest, size * .62f)
    }

    /** The game's icon and number, from the upper left corner. Beside the lives, the lucky charms. */
    private fun Pen.draw(counter: Counter, v: GamePanelFrame, x: Float, y: Float, size: Float) {
        val icon = iconWide(counter, size)
        if (!picture(counter.icon, x, y, icon, size) && counter.caption.isNotEmpty()) {
            label(counter.caption, x + icon, y + size * .66f, max(size * .38f, 28f), LIGHT, Pen.RIGHT, width = icon)
        }
        var at = x + icon + size * .1f
        if (counter is Counter.Boss) {
            val high = size * .42f
            val up = y + (size - high) / 2
            box(at, up, size * BAR, high, DARK, 0f)
            box(at, up, size * BAR * counter.left / 100, high, RED, 0f)
            frame(at, up, size * BAR, high)
            return
        }
        if (counter is Counter.Health) {
            for (i in 0 until counter.of) {
                val there = i < counter.left
                if (!picture(if (there) "own_b" else "own_m", at + i * size * PART, y, size * PART, size)) {
                    box(at + i * size * PART, y + size * .2f, size * PART - 4, size * .6f, if (there) GREEN else DARK, 0f)
                }
            }
            return
        }
        at = digits(counter.text, at, y, size)
        if (counter.rest.isNotEmpty()) digits(counter.rest, at, y, size * .62f, gold = true)
        // The game has them hanging on his bag. He can carry two.
        if (counter is Counter.Lives) for (i in 0 until MOST_CHARMS) {
            horseshoe(at + size * (.32f + i * .42f), y + size * .5f, size * .17f, i < SlyCooperFrame(v).charms)
        }
    }

    private fun Pen.horseshoe(x: Float, y: Float, radius: Float, there: Boolean) {
        path.rewind()
        path.moveTo(x - radius * .62f, y + radius * 1.2f)
        path.cubicTo(x - radius * 1.9f, y - radius * 1.5f, x + radius * 1.9f, y - radius * 1.5f, x + radius * .62f, y + radius * 1.2f)
        stroke(if (there) GOLD else FAINT, if (there) radius * .62f else 3f)
        canvas.drawPath(path, paint)
        if (there) for (side in intArrayOf(-1, 1)) for (nail in 0..1) {
            disc(x + side * radius * (.92f - nail * .14f), y + radius * (.1f + nail * .62f), radius * .1f, DARK)
        }
    }

    /** The moves he can choose with L2 and R2, and the one that the triangle button does now. */
    private fun Pen.moves(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, columns: Int) {
        val panel = SlyCooperFrame(v)
        panel(x, y, w, h)
        val button = min(h * .3f, 48f)
        val shape = 36f / 32
        val head = y + 8
        if (!picture("l2", x + PAD, head, button * shape, button)) label("L2", x + PAD, head + button * .75f, button * .7f, LIGHT)
        if (!picture("r2", x + PAD + button * shape + 8, head, button * shape, button)) {
            label("R2", x + PAD + button * shape + 8, head + button * .75f, button * .7f, LIGHT)
        }
        val held = panel.selected
        val from = x + w - PAD - wordsWide(MOVES[held], button) - button - 10
        if (!picture("triangle", from, head, button, button)) disc(from + button / 2, head + button / 2, button / 2, GREEN)
        words(MOVES[held], from + button + 10, head, button, YELLOW)
        val own = MOVES.indices.filter { panel.learned(it) }
        val rows = (MOVES.size + columns - 1) / columns
        val cellWide = (w - 2 * PAD) / columns
        val cells = head + button + 6
        val cellHigh = (y + h - 6 - cells) / rows
        own.forEachIndexed { i, move ->
            val left = x + PAD + i % columns * cellWide
            val up = cells + i / columns * cellHigh
            val text = min(cellHigh * .86f, if (rows == 1) 56f else 42f)
            words(MOVES[move], left + (cellWide - min(wordsWide(MOVES[move], text), cellWide - 6)) / 2, up + (cellHigh - text) / 2, text,
                if (move == held) YELLOW else LIGHT, cellWide - 6)
        }
    }

    // ---- What the game's pictures are drawn with ----

    private fun Pen.panel(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, PANEL, 0f)
        frame(x, y, w, h)
    }

    /** The blue edge of the game's menus. */
    private fun Pen.frame(x: Float, y: Float, w: Float, h: Float) {
        line(x, y, x + w, y, BLUE, 5f)
        line(x, y + h, x + w, y + h, BLUE, 5f)
        line(x, y, x, y + h, BLUE, 5f)
        line(x + w, y, x + w, y + h, BLUE, 5f)
    }

    private fun Pen.icon(thing: Thing, got: Boolean, x: Float, y: Float, size: Float) {
        if (picture(if (got) thing.icon else "no${thing.icon}", x, y, size * thing.shape, size)) return
        val middle = x + size * thing.shape / 2
        disc(middle, y + size / 2, size * .36f, thing.color)
        if (!got) disc(middle, y + size / 2, size * .26f, DARK)
    }

    /** Text in the game's letters, [size] high with room above and below, from the upper left corner. Narrower than [width]. */
    private fun Pen.words(text: String, x: Float, y: Float, size: Float, color: Int, width: Float = Float.MAX_VALUE) {
        val natural = wordsWide(text, size)
        val k = if (natural > width) width / natural else 1f
        val high = size * k
        if (!pictures.text(canvas, LETTERS, text, x, y + (size - high) / 2, high * LETTERS.width / LETTERS.height, high, color)) {
            label(text, x, y + size * .74f, max(size * .8f, LEAST), color, bold = true, width = width)
        }
    }

    private fun Pen.wordsWide(text: String, size: Float): Float {
        val wide = pictures.width(LETTERS, text)
        return if (wide > 0) wide * size / LETTERS.height else text.length * size * .42f
    }

    /** A number in the letters of the game's counters. Returns where it ends. */
    private fun Pen.digits(text: String, x: Float, y: Float, size: Float, gold: Boolean = false): Float {
        if (!pictures.text(canvas, if (gold) GOLD_DIGITS else DIGITS, narrow(text), x, y, size * DIGITS.width / DIGITS.height, size, 0)) {
            label(text, x, y + size * .82f, max(size * .8f, LEAST), if (gold) GOLD else Pen.INK, bold = true)
        }
        return x + digitsWide(text, size)
    }

    private fun Pen.digitsWide(text: String, size: Float): Float {
        val wide = pictures.width(DIGITS, narrow(text))
        return if (wide > 0) wide * size / DIGITS.height else text.length * max(size * .8f, LEAST) * .62f
    }

    private fun narrow(text: String): String = String(CharArray(text.length) { if (text[it].isDigit()) 'a' + (text[it] - '0') else text[it] })

    /** A name out of the game, by its row in the picture "names". */
    private fun Pen.name(row: Int): String? {
        val letters = pictures.numbers("names") ?: return null
        val text = StringBuilder()
        for (i in row * NAME until (row + 1) * NAME) {
            val four = letters.getOrNull(i)?.toRawBits() ?: return null
            for (k in 0..3) {
                val letter = four shr k * 8 and 0xff
                if (letter == 0) return text.toString().ifEmpty { null }
                text.append(letter.toChar())
            }
        }
        return text.toString()
    }

    private object Names {
        const val PARIS = 50
        const val HIDEOUT = 51
    }

    /** What a level can have, with the game's own bit for it. */
    private enum class Thing(val bit: Int, val icon: String, val shape: Float, val color: Int) {
        Key(2, "key", 62f / 62, 0xff3f8fe0.toInt()),
        Vault(4, "vault", 61f / 62, 0xffd8b040.toInt()),
        Sprint(8, "sprint", 53f / 62, 0xffd04038.toInt()),
    }

    /** One of the levels, as GamePanels::ThiefLevel describes it. */
    private class Level(v: GamePanelFrame, world: Int, number: Int) {
        private val index = (world - 1) * LEVELS + number
        private val earned = SlyCooperFrame(v).earned(index)
        private val offered = SlyCooperFrame(v).offered(index)
        val visited get() = earned and 1 != 0
        val open = SlyCooperFrame(v).open(index)
        val best = SlyCooperFrame(v).best(index)
        fun has(thing: Thing) = offered and thing.bit != 0
        fun got(thing: Thing) = earned and thing.bit != 0
    }

    /** One of the worlds, as GamePanels::ThiefWorld describes it. */
    private class World(v: GamePanelFrame, world: Int) {
        val known = SlyCooperFrame(v).known(world - 1)
        val gate = SlyCooperFrame(v).gate(world - 1)
        private val keys = SlyCooperFrame(v).keys(world - 1)
        private val vaults = SlyCooperFrame(v).vaults(world - 1)
        private val sprints = SlyCooperFrame(v).sprints(world - 1)
        fun got(thing: Thing) = when (thing) {
            Thing.Key -> keys
            Thing.Vault -> vaults
            Thing.Sprint -> sprints
        }
    }

    companion object {
        private fun time(tenths: Int): String = "${tenths / 600}:${(tenths / 10 % 60).toString().padStart(2, '0')}"

        /** The parts of the pictures, in the order of SLY_COOPER_TEXTURES in panels/SlyCooper/SlyCooper.cpp. */
        private const val MAPS_PART = 2
        private const val LETTERS_PART = 4
        private val OF_WORLD = arrayOf("world", "part", "places")

        /** GamePanels::THIEF_WORLDS and what stands beside it. */
        private const val WORLDS = 5
        private const val LEVELS = 9
        private const val HIDEOUT = 6
        private const val MIDDLE_BEHIND = 9 // the parts of a map after those of its levels
        private const val VAN = 10
        private const val PARTS = 11
        private const val PLACE = 6 // numbers for each part
        private const val NAME = 6 // numbers of four characters each
        private const val MOST_CHARMS = 2
        private const val ICON_HIGH = 62f // of the game's pictures
        private const val EXTRAS = 4
        private const val CLOCK = 'T'.code
        private const val BOSS = 'z'.code
        private const val HEALTH = 's'.code

        /** The moves in the order of the game's list, with the words it has for them beside the triangle button. */
        private val MOVES = arrayOf("Dive", "Roll", "Slow", "Mine", "Fast", "Decoy", "Stun")

        private val LETTERS = Sheet(
            "letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?'.,:-/%", 16, 36, 41, shaped = true, gap = 2, space = 11,
        )

        /** Letters stand for the digits here. Real ones would all be as wide as the widest, and the game's 1 is narrow. */
        private val DIGITS = digitSheet("digits")
        private val GOLD_DIGITS = digitSheet("gold")
        private fun digitSheet(name: String) = Sheet(name, "abcdefghij/%:.", 16, 38, 62, shaped = true, gap = 0, space = 16)

        private const val LEAST = 32f // of a text in the letters of the app
        private const val EDGE = 24f
        private const val RIGHT_EDGE = GamePanelFit.WIDTH - EDGE
        private const val GAP = 18f
        private const val PAD = 12f
        private const val HEAD = 56f
        private const val STRIP = 172f
        private const val MOST_MAP = 800f
        private const val CARD_TEXT = 96f
        private const val KEY_MARK = 46f
        private const val PLATE_TEXT = 42f
        private const val PLATE_ICON = 46f
        private const val PLATE_TIME = 40f
        private const val BAR = 4.2f // how wide a boss's bar is, in heights of its icon
        private const val PART = 24f / 62 // and one part of the bar of someone's health
        private const val MASK_SHAPE = 32f / 44

        private const val NIGHT = 0xff0a0f1a.toInt()
        private const val LIGHT = 0xffd2d2d2.toInt()
        private const val FAINT = 0xff8b929c.toInt()
        private const val YELLOW = 0xffe6d83a.toInt()
        private const val GOLD = 0xffc9a83c.toInt()
        private const val RED = 0xffc01810.toInt()
        private const val GREEN = 0xff18b040.toInt()
        private const val BLUE = 0xff0a72bc.toInt()
        private const val DARK = 0xff0b0e12.toInt()
        private const val PANEL = 0xc0000000.toInt()
        private const val PLATE = 0xd8000000.toInt()
        private const val SHADE = 0x48000000
        private const val CHOSEN = 0x30ffffff

        /** The colour behind everything: that of Paris at night, and then a dark one of each world's map. */
        private val GROUNDS = intArrayOf(
            0xff151a38.toInt(), 0xff0b3a40.toInt(), 0xff43300f.toInt(), 0xff2c3411.toInt(), 0xff2c2048.toInt(), 0xff14142e.toInt(),
        )
    }
}
