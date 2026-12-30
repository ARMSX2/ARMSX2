// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Dragon Quest VIII: the party, the money and the map of the place, if the game has one to show there. In a fight the
 * party is large and has its tension, and the enemies are beside it by name and number, which is all the game tells.
 */
internal class DragonQuestGauges : GameGauges() {
    /** The map of the world comes as the four squares around the nearest corner. */
    override val mapColumns get() = 2

    override fun beside(scene: Int, other: Int): Boolean =
        scene shr 24 == WORLD && other shr 24 == WORLD &&
            abs((scene and 15) - (other and 15)) <= 1 && abs((scene shr 4 and 15) - (other shr 4 and 15)) <= 1

    private var scene = -1
    private var since = 0L

    /** Whether the map of a place he has just come to may still be loading. */
    private var waiting = false

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val panel = DragonQuest8Frame(v)
        if (panel.scene != scene) {
            scene = panel.scene
            since = now
        }
        val before = waiting
        waiting = scene != 0 && now - since < WAIT_MS
        return waiting != before
    }

    override fun reset() {
        scene = -1
        waiting = false
    }

    override val bar = BarColours(GROUND, INK, GOLD)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Party)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = DragonQuest8Frame(v)
        val party = List(panel.members) { Member(v, it) }
        when {
            panel.foes >= 0 -> {
                column(party, first, last - first) { member, y, h -> fighter(member, LEFT, y, 820f, h) }
                foes(v, 876f, first, RIGHT_EDGE - 876f, last - first)
            }
            panel.scene != 0 && (waiting || pictures.hasStreets || pictures.numbers("floors") != null) -> {
                val width = pick(640f, 744f)
                window(LEFT, first, width, last - first)
                place(v, LEFT + 24f, first + pick(54f, 62f), width - 48f)
                map(v, LEFT + 12f, first + pick(76f, 88f), width - 24f, pick(532f, 660f))
                if (high) moneyInRows(v, LEFT + 24f, first + 748f, width - 48f, last - first - 748f) else money(v, LEFT + 24f, last - 26f, width - 48f)
                val x = LEFT + width + pick(20f, 14f)
                column(party, first, last - first) { member, y, h -> card(member, x, y, RIGHT_EDGE - x, h) }
            }
            else -> {
                val width = RIGHT_EDGE - LEFT
                window(LEFT, first, width, 130f)
                place(v, LEFT + 30f, first + 80f, 610f)
                money(v, LEFT + 680f, first + 94f, width - 710f)
                val top = first + 130f + GAP
                if (party.size <= 2) {
                    column(party, top, last - top, pick(367f, 850f)) { member, y, h -> card(member, LEFT, y, width, h) }
                } else {
                    val half = (width - GAP) / 2
                    val h = (last - top - GAP) / 2
                    party.forEachIndexed { i, member -> card(member, LEFT + i % 2 * (half + GAP), top + i / 2 * (h + GAP), half, h) }
                }
            }
        }
    }

    /** Hands each of the party its share of a column's height, but not more than [most]. */
    private inline fun Pen.column(party: List<Member>, y: Float, h: Float, most: Float = pick(367f, 493f), draw: (Member, Float, Float) -> Unit) {
        val each = min((h + GAP) / party.size.coerceAtLeast(1) - GAP, most)
        party.forEachIndexed { i, member -> draw(member, y + i * (each + GAP), each) }
    }

    /** The game's windows: dark blue with a light rim. */
    private fun Pen.window(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, RIM, 16f)
        box(x + 4f, y + 4f, w - 8f, h - 8f, WINDOW, 12f)
    }

    // ---- The party ----

    private fun colour(value: Int, most: Int) = if (value == 0) RED else if (value * 4 <= most) ORANGE else INK

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, OFF, h / 2)
        if (value > 0 && most > 0) box(x, y, (w * value / most).coerceIn(min(h, w), w), h, color, h / 2)
    }

    /** The game's word for being dead, or what else is wrong. The game shows the first of these only, and here is room for three. */
    private fun troubles(member: Member): List<String> {
        if (member.health == 0) return listOf("DECEASED")
        val all = member.ailments.map { it.name.uppercase(Locale.ROOT) }
        return if (all.size <= 3) all else all.take(3) + "+${all.size - 3}"
    }

    /** One of the party while it walks about. */
    private fun Pen.card(member: Member, x: Float, y: Float, w: Float, h: Float) {
        // One that is high for its width has each bar below its value.
        if (high && h > w * .6f) return highCard(member, x, y, w, h)
        window(x, y, w, h)
        val down = h / 178f
        val s = min(down, w / 440f)
        val left = x + 24f
        val right = x + w - 24f
        label(member.name, left, y + 48f * down, 40f * s, if (member.health == 0) RED else INK, bold = true, width = w * .6f)
        label("Lv ${member.level}", right, y + 48f * down, 34f * s, GOLD, RIGHT, bold = true)
        fun row(caption: String, baseline: Float, value: Int, most: Int, text: Int, color: Int) {
            label(caption, left, baseline, 28f * s, DIM, bold = true)
            label("$value / $most", right, baseline, 34f * s, text, RIGHT, bold = true, width = 180f * s)
            meter(left + 56f * s, baseline - 19f * s, w - 48f - 250f * s, 16f * s, value, most, color)
        }
        row("HP", y + 92f * down, member.health, member.mostHealth, colour(member.health, member.mostHealth), HEALTH)
        row("MP", y + 128f * down, member.magic, member.mostMagic, INK, MAGIC)
        // What is wrong with him needs the room of the next level when it is much.
        val troubles = troubles(member).joinToString("  ")
        val room = w - 48f
        val alone = troubles.length > 16 || (high && troubles.isNotEmpty())
        if (!alone) {
            val next = if (member.toNext > 0) "NEXT LEVEL ${"%,d".format(Locale.US, member.toNext)}" else "HIGHEST LEVEL"
            label(next, left, y + 163f * down, pick(25f, 31f) * s, DIM, bold = true, width = if (troubles.isEmpty()) room else room * .5f)
        }
        label(troubles, right, y + 163f * down, pick(27f, 31f) * s, if (member.health == 0) RED else SICK, RIGHT, bold = true,
            width = if (alone) room else room * .47f)
    }

    private fun Pen.highCard(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val left = x + 26f
        val right = x + w - 26f
        val s = min(h / 325f, w / 350f)
        label(member.name, left, y + h * .16f, 46f * s, if (member.health == 0) RED else INK, bold = true, width = w * .58f)
        label("Lv ${member.level}", right, y + h * .16f, 40f * s, GOLD, RIGHT, bold = true, width = w * .3f)
        fun row(caption: String, baseline: Float, value: Int, most: Int, text: Int, color: Int) {
            label(caption, left, baseline, 36f * s, DIM, bold = true)
            label("$value / $most", right, baseline, 52f * s, text, RIGHT, bold = true, width = w - 60f - 60f * s)
            meter(left, baseline + 14f * s, right - left, 20f * s, value, most, color)
        }
        row("HP", y + h * .4f, member.health, member.mostHealth, colour(member.health, member.mostHealth), HEALTH)
        row("MP", y + h * .66f, member.magic, member.mostMagic, INK, MAGIC)
        val troubles = troubles(member).joinToString("  ")
        val next = if (member.toNext > 0) "NEXT LEVEL ${"%,d".format(Locale.US, member.toNext)}" else "HIGHEST LEVEL"
        // There is no room for both.
        if (troubles.isEmpty()) label(next, left, y + h * .91f, 34f * s, DIM, bold = true, width = right - left)
        else label(troubles, left, y + h * .91f, 34f * s, if (member.health == 0) RED else SICK, bold = true, width = right - left)
    }

    /** One of the party in a fight. */
    private fun Pen.fighter(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val down = h / 178f
        val s = min(down, pick(1.3f, 1.55f))
        label(member.name, x + 24f, y + 54f * down, 44f * s, if (member.health == 0) RED else INK, bold = true, width = 232f)
        label("Lv ${member.level}", x + 24f, y + 92f * down, 30f * s, GOLD, bold = true)
        val troubles = troubles(member)
        val lines = troubles.chunked(if (troubles.size > 2) 2 else 1)
        lines.forEachIndexed { i, line ->
            val baseline = y + (if (lines.size > 1) 128f + i * 30f else 145f) * down
            label(line.joinToString("  "), x + 24f, baseline, 27f * s, if (member.health == 0) RED else SICK, bold = true, width = pick(240f, 250f))
        }

        val from = x + 286f
        val until = x + 616f
        fun row(caption: String, baseline: Float, size: Float, value: Int, most: Int, text: Int) {
            label(caption, from, baseline, 30f * s, DIM, bold = true)
            label("/ $most", until, baseline, size * pick(.5f, .56f), DIM, RIGHT, bold = true, width = 96f)
            label("$value", until - 104f, baseline, size, text, RIGHT, bold = true, width = pick(170f, 156f))
        }
        row("HP", y + 76f * down, 74f * s, member.health, member.mostHealth, colour(member.health, member.mostHealth))
        meter(from, y + 88f * down, until - from, 14f * s, member.health, member.mostHealth, HEALTH)
        row("MP", y + 147f * down, 48f * s, member.magic, member.mostMagic, INK)
        meter(from, y + 157f * down, until - from, 9f * s, member.magic, member.mostMagic, MAGIC)

        val middle = x + 716f
        val color = if (member.tension == 100) GOLD else if (member.tension > 0) TENSION else OFF
        label("TENSION", middle, y + 42f * down, 25f * s, if (member.tension > 0) INK else DIM, CENTER, bold = true)
        label("${member.tension}", middle, y + 116f * down, 76f * s, color, CENTER, bold = true, width = 188f)
        val step = Member.TENSION.indexOf(member.tension)
        for (i in 0..3) box(middle - 78f + i * 40f, y + 138f * down, 34f, 16f * s, if (i < step) color else OFF, 6f)
    }

    // ---- The enemies ----

    private fun Pen.foes(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        label("ENEMIES", x + 24f, y + pick(54f, 62f), pick(32f, 38f), DIM, bold = true)
        for (i in 0 until DragonQuest8Frame(v).foes) {
            val foe = FoeKind(v, i)
            val top = y + pick(84f, 96f) + i * pick(162f, 222f)
            line(x + 24f, top, x + w - 24f, top, OFF, 3f)
            label("\u00d7 ${foe.count}", x + w - 24f, top + pick(140f, 190f), pick(54f, 72f), GOLD, RIGHT, bold = true)
            // A long name goes on two lines.
            val cut = if (foe.name.length > 14) foe.name.lastIndexOf(' ', 14) else -1
            val lines = if (cut > 0) listOf(foe.name.take(cut), foe.name.substring(cut + 1)) else listOf(foe.name)
            lines.forEachIndexed { n, line ->
                label(line, x + 24f, top + pick(50f, 60f) + n * pick(42f, 54f), pick(40f, 50f), bold = true, width = w - 48f)
            }
        }
    }

    // ---- The place ----

    /** Its name, and a sun or a moon. */
    private fun Pen.place(v: GamePanelFrame, x: Float, baseline: Float, w: Float) {
        val name = DragonQuest8Frame(v).place
        val night = DragonQuest8Frame(v).night != 0
        // Without a name the time of day is at the start of the line.
        val right = if (name.isEmpty()) x + 150f else x + w
        val cx = right - 122f
        disc(cx, baseline - 13f, 17f, if (night) MOON else GOLD)
        if (night) disc(cx + 9f, baseline - 18f, 14f, WINDOW)
        label(if (night) "NIGHT" else "DAY", right, baseline, pick(30f, 32f), if (night) MOON else GOLD, RIGHT, bold = true)
        label(name, x, baseline, pick(40f, 46f), bold = true, width = w - 156f)
    }

    /** The money in rows of their own, which share the height [h] below the map of a high page. */
    private fun Pen.moneyInRows(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = DragonQuest8Frame(v)
        val sums = listOf("GOLD" to panel.money, "IN THE BANK" to panel.bank).filter { it.first == "GOLD" || it.second > 0 }
        sums.forEachIndexed { i, (caption, value) ->
            val baseline = y + h * (i + .5f) / sums.size + 26f
            label(caption, x, baseline, 38f, DIM, bold = true)
            label("%,d".format(Locale.US, value), x + w, baseline, 76f, GOLD, RIGHT, bold = true, width = w - 280f)
        }
    }

    private fun Pen.money(v: GamePanelFrame, x: Float, baseline: Float, w: Float) {
        val panel = DragonQuest8Frame(v)
        fun sum(caption: String, value: Int, at: Float, align: android.graphics.Paint.Align) {
            label(caption, at, baseline - 52f, pick(25f, 27f), DIM, align, bold = true)
            label("%,d".format(Locale.US, value), at, baseline, 48f, GOLD, align, bold = true, width = w * .48f)
        }
        sum("GOLD", panel.money, x, android.graphics.Paint.Align.LEFT)
        if (panel.bank > 0) sum("IN THE BANK", panel.bank, x + w, RIGHT)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        canvas.save()
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + h)
        path.lineTo(x, y + h)
        path.close()
        canvas.clipPath(path)
        canvas.drawColor(PARCHMENT)
        val floors = pictures.numbers("floors")
        when {
            pictures.hasStreets -> world(v, x + w / 2, y + h / 2, w / Floor.WIDTH * WORLD_SCALE)
            floors != null -> floor(v, floors, x, y, w, h)
        }
        canvas.restore()
    }

    /** The world around him. The page has the four squares of it that meet at the corner which the scene's number stands for. */
    private fun Pen.world(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val panel = DragonQuest8Frame(v)
        val corner = panel.scene
        val east = (panel.east / 10f - WORLD_WEST) / SQUARE - (corner and 15)
        val south = (-panel.north / 10f - WORLD_NORTH) / SQUARE - (corner shr 4 and 15)
        pictures.around(canvas, "map", x - east * Floor.WIDTH * k, y - south * Floor.HEIGHT * k, k)
        arrow(x, y, panel.facing.toFloat())
    }

    private fun Pen.floor(v: GamePanelFrame, floors: FloatArray, x: Float, y: Float, w: Float, h: Float) {
        val (at, faces) = position(v, floors, pictures.numbers("houses") ?: FloatArray(0))
        // The pictures of towns have a torn edge on black, which stays outside.
        val k = min(w / (Floor.WIDTH - 2 * EDGE), h / (Floor.HEIGHT - 2 * EDGE))
        val left = x + w / 2 - Floor.WIDTH / 2 * k
        val top = y + h / 2 - Floor.HEIGHT / 2 * k
        val floor = Floor(floors, at?.floor ?: 0)
        picture("floor${floor.index}", left, top, Floor.WIDTH * k, Floor.HEIGHT * k)
        if (at == null) return
        val px = (left + at.x * k).coerceIn(x + 12f, x + w - 12f)
        val py = (top + at.y * k).coerceIn(y + 12f, y + h - 12f)
        enlarged(pick(1f, 1.2f), px, py) { if (faces != null) arrow(px, py, faces) else spot(px, py) }
    }

    /** In a building of a town he is somewhere inside, so there is no direction. */
    private fun Pen.spot(x: Float, y: Float) {
        disc(x, y, 15f, WHITE)
        disc(x, y, 11f, RED)
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 24f)
        path.lineTo(x + 16f, y + 17f)
        path.lineTo(x, y + 8f)
        path.lineTo(x - 16f, y + 17f)
        path.close()
        stroke(WHITE, 8f)
        canvas.drawPath(path, paint)
        fill(RED)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** A place on the picture of a floor. */
    internal class Spot(val floor: Int, val x: Float, val y: Float)

    /**
     * How a place in the game's world is found on the map of a floor. The numbers are those of the emulator's side
     * (DragonQuest8.cpp): the room, a place to count from, what goes across and down the picture, what goes ahead, a
     * distance, the picture's middle, and the two corners of the box in which the floor counts.
     */
    internal class Floor(private val numbers: FloatArray, val index: Int) {
        private fun at(i: Int) = numbers[index * SIZE + i]
        private fun along(i: Int, x: Float, y: Float, z: Float) = at(i) * (x - at(1)) + at(i + 1) * (y - at(2)) + at(i + 2) * (z - at(3))

        fun counts(room: Int, x: Float, y: Float, z: Float) = (at(0) == 0f || at(0) == room.toFloat()) &&
            x >= at(16) && y >= at(17) && z >= at(18) && x <= at(19) && y <= at(20) && z <= at(21)

        /** The place on the picture, or null behind the one who looks. */
        fun place(x: Float, y: Float, z: Float): Spot? {
            val there = along(10, x, y, z) + at(13)
            return if (there <= 0) null else Spot(index, at(14) + along(4, x, y, z) / there, at(15) + along(7, x, y, z) / there)
        }

        companion object {
            const val SIZE = 22
            const val WIDTH = 512f
            const val HEIGHT = 448f
        }
    }

    internal companion object {
        /** A map is given this long to come from the disc before the page does without it. */
        const val WAIT_MS = 4000L

        /** Where he is on the maps of a place, if it shows there, and which way he faces, if that means anything. */
        fun position(v: GamePanelFrame, floors: FloatArray, houses: FloatArray): Pair<Spot?, Float?> {
            val panel = DragonQuest8Frame(v)
            val room = panel.room
            for (i in 0 until houses.size / HOUSE_SIZE) {
                val at = i * HOUSE_SIZE
                if (houses[at] == room.toFloat() && floors.isNotEmpty())
                    return Floor(floors, 0).place(houses[at + 1], houses[at + 2], houses[at + 3]) to null
            }
            val x = panel.east / 10f
            val y = panel.height / 10f
            val z = -panel.north / 10f
            val floor = (0 until floors.size / Floor.SIZE).map { Floor(floors, it) }.find { it.counts(room, x, y, z) } ?: return null to null
            val here = floor.place(x, y, z) ?: return null to null
            // The map is seen at an angle, so his direction there is where one more step would take him.
            val angle = panel.facing * PI.toFloat() / 180
            val there = floor.place(x + sin(angle), y, z - cos(angle)) ?: return here to null
            return here to (atan2(there.x - here.x, here.y - there.y) * 180 / PI.toFloat())
        }

        const val HOUSE_SIZE = 4

        /** The kind of a scene that is a part of the world. */
        private const val WORLD = 3

        /** The world's edges and one of its squares, in the game's unit. */
        private const val WORLD_WEST = -58000f
        private const val WORLD_NORTH = -42000f

        /** Large enough that the four squares fill the window when he is a little closer to another corner than to theirs. */
        private const val WORLD_SCALE = 16f / 15
        private const val SQUARE = 16000f

        /** How much of the picture of a town is left out on each side, in its pixels. */
        private const val EDGE = 27f

        private const val LEFT = 36f
        private const val RIGHT_EDGE = 1244f
        private const val GAP = 10f

        /** Where the windows begin and end. */
        private val Pen.first get() = pick(28f, -98f)
        private val Pen.last get() = pick(772f, 898f)

        private const val GROUND = 0xff0c1526.toInt()
        private const val WINDOW = 0xff14253f.toInt()
        private const val RIM = 0xffb9c6d8.toInt()
        private const val OFF = 0xff33486a.toInt()
        private const val DIM = 0xff9fb2cc.toInt()
        private const val GOLD = 0xffffd36b.toInt()
        private const val HEALTH = 0xffe0584a.toInt()
        private const val MAGIC = 0xff5aa9ee.toInt()
        private const val ORANGE = 0xffffa04d.toInt()
        private const val RED = 0xffff6157.toInt()
        private const val SICK = 0xffc99bff.toInt()
        private const val TENSION = 0xffff8fd0.toInt()
        private const val MOON = 0xffcfdcf2.toInt()
        private const val WHITE = 0xffffffff.toInt()
        private const val PARCHMENT = 0xffc9a878.toInt()
    }
}
