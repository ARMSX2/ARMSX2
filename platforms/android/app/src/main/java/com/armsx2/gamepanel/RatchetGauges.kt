// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Ratchet & Clank: Up Your Arsenal: nanotech, bolts, the area's map, and the weapons. The one in hand is drawn large. Below
 * it every weapon the player owns has a place, which stays the same while he switches and shoots, and is red when it runs low.
 */
internal class RatchetGauges : GameGauges() {
    /** The number of the weapon last held. It stays on the page while the wrench or a gadget is in his hand, for he draws it next. */
    private var last = 0

    /** Whether the map shows only what is near the player. */
    private var near = false

    /** The map, which is the first of the game's pictures in memory. */
    override val changing get() = GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame): Int = v[Field.Unexplored] + 1

    /**
     * The map comes with the ground he has seen in white and the rest of it in grey, which the game darkens too. The icons
     * are grey, for the game to draw twice as bright.
     */
    override fun recolour(name: String, pixels: IntArray) {
        for (i in pixels.indices) {
            val c = pixels[i]
            pixels[i] = when {
                name != "area" -> (c and ALPHA) or ((c and 0xff) * 2).coerceAtMost(255) * 0x010101
                c == 0 -> 0
                else -> if (c == WHITE) SEEN else UNSEEN
            }
        }
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (v[Field.Selected] >= 0) last = Gun(v, v[Field.Selected]).number
        return false
    }

    override fun reset() {
        last = 0
    }

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (v[Field.Unexplored] < 0 || x > LEFT + WIDTH || y < MAP_TOP) return false
        near = !near
        return true
    }

    override val bar = BarColours(GROUND, INK, ORANGE)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Money, Item.Weapon)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        health(v)
        map(v)
        val guns = List(v[Field.Weapons]) { Gun(v, it) }
        hand(card(v, guns), v[Field.Held])
        all(guns)
    }

    /** What the large card shows: a weapon, the number of something else that he has or holds, or both. */
    internal class Card(val gun: Gun?, val item: Int?)

    /** Without a weapon it is the wrench at least, which he always has. */
    internal fun card(v: GamePanelFrame, guns: List<Gun>): Card {
        val gun = guns.find { it.inHand } ?: guns.find { it.number == last }
        return Card(gun, v[Field.Held].takeIf { it in OTHERS } ?: WRENCH.takeIf { gun == null })
    }

    private fun Pen.health(v: GamePanelFrame) {
        val most = v[Field.Capacity].coerceAtLeast(1)
        val color = if (v[Field.Health] * 4 <= most) RED else CYAN
        label("NANOTECH", LEFT, 58f, 28f, DIM, bold = true)
        label("${v[Field.Health]}", LEFT + 180f, 148f, 104f, color, RIGHT, bold = true, width = 180f)
        label("/ $most", LEFT + 192f, 148f, 46f, DIM, bold = true, width = 95f)
        label("BOLTS", LEFT + WIDTH, 58f, 28f, DIM, RIGHT, bold = true)
        label("%,d".format(Locale.US, v[Field.Money]), LEFT + WIDTH, 140f, 66f, GOLD, RIGHT, bold = true, width = 275f)
        meter(LEFT, 168f, WIDTH, 24f, v[Field.Health], most, color)
        val need = v[Field.ExperienceCap]
        label("NEXT LEVEL", LEFT, 234f, 26f, DIM, bold = true)
        label(if (need > 0) "${v[Field.Experience]} / $need" else "MAX", LEFT + WIDTH, 234f, 26f, INK, RIGHT, bold = true, width = 170f)
        meter(LEFT + 175f, 218f, 225f, 12f, if (need > 0) v[Field.Experience] else 1, need.coerceAtLeast(1), GOLD)
    }

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, OFF, h / 2)
        if (value > 0) box(x, y, (w * value / most).coerceIn(h, w), h, color, h / 2)
    }

    private fun Pen.map(v: GamePanelFrame) {
        box(LEFT, MAP_TOP, WIDTH, BOTTOM - MAP_TOP, FRAME, 18f)
        val centre = LEFT + WIDTH / 2
        val middle = (MAP_TOP + BOTTOM) / 2
        if (v[Field.Unexplored] < 0) {
            label("NO MAP OF THIS AREA", centre, middle + 12f, 34f, DIM, CENTER, bold = true)
            return
        }
        canvas.save()
        path.rewind()
        path.moveTo(LEFT + 6f, MAP_TOP + 6f)
        path.lineTo(LEFT + WIDTH - 6f, MAP_TOP + 6f)
        path.lineTo(LEFT + WIDTH - 6f, BOTTOM - 6f)
        path.lineTo(LEFT + 6f, BOTTOM - 6f)
        path.close()
        canvas.clipPath(path)
        // Units to a pixel of the map, and the player's place from the map's centre.
        val k = if (near) 3f else (BOTTOM - MAP_TOP - 12f) / 512
        val east = v[Field.East] * k / 100
        val south = -v[Field.North] * k / 100
        val x = if (near) centre - east else centre
        val y = if (near) middle - south else middle
        pictures.around(canvas, "area", x, y, k)
        label(I18n.get("secondScreen.gauges.tapZoom"), LEFT + 18f, BOTTOM - 18f, 22f, DIM, bold = true, width = 250f)
        arrow(x + east, y + south, v[Field.Facing].toFloat())
        canvas.restore()
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 21f)
        path.lineTo(x + 15f, y + 16f)
        path.lineTo(x, y + 8f)
        path.lineTo(x - 15f, y + 16f)
        path.close()
        stroke(GROUND, 8f)
        canvas.drawPath(path, paint)
        fill(WHITE)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /**
     * The weapon in his hand, or the one he will draw next. While he holds something else, that has a line of its own, so that
     * nothing moves when he swings the wrench between two shots.
     */
    private fun Pen.hand(card: Card, held: Int) {
        box(RIGHT_LEFT, 30f, WIDTH, 262f, FRAME, 18f)
        val right = RIGHT_LEFT + WIDTH - 22f
        val gun = card.gun
        val other = OTHERS[card.item]
        if (gun == null) {
            label(other ?: "", RIGHT_LEFT + 22f, 78f, 40f, if (card.item == held) ORANGE else DIM, bold = true, width = WIDTH - 44f)
            if (card.item == WRENCH) wrench(RIGHT_LEFT + 22f, 92f, 150f, INK)
            return
        }
        label(name(gun), RIGHT_LEFT + 22f, 78f, 40f, if (gun.inHand) ORANGE else DIM, bold = true, width = WIDTH - 44f)
        icon(gun, RIGHT_LEFT + 22f, 92f, 150f)
        if (other != null) {
            label(other, right, 106f, 26f, ORANGE, RIGHT, bold = true)
            if (card.item == WRENCH) wrench(right - 232f, 80f, 30f, ORANGE)
        }
        val color = if (gun.inHand || runsLow(gun)) colour(gun) else DIM
        if (gun.most > 0) {
            label("/ ${gun.most}", right - 120f, 206f, 50f, DIM, bold = true, width = 120f)
            label("${gun.left}", right - 132f, 206f, 122f, color, RIGHT, bold = true, width = 235f)
            meter(RIGHT_LEFT + 190f, 224f, WIDTH - 212f, 20f, gun.left, gun.most, color)
        } else {
            label("NO AMMO NEEDED", right, 180f, 36f, DIM, RIGHT, bold = true, width = 330f)
        }
        // How far it is to its next version.
        meter(RIGHT_LEFT + 22f, 264f, WIDTH - 44f, 10f, gun.progress, 100, GOLD)
    }

    /** All his weapons in the order of the game's own menu, on tiles as large as there is room for. */
    private fun Pen.all(guns: List<Gun>) {
        if (guns.isEmpty()) return
        val columns = if (guns.size > 10) 5 else if (guns.size > 3) ceil(guns.size / 2f).toInt() else 3
        val rows = (guns.size + columns - 1) / columns
        val width = (WIDTH - (columns - 1) * GAP) / columns
        val height = ((BOTTOM - ALL_TOP + GAP) / rows - GAP).coerceAtMost(200f)
        guns.forEachIndexed { i, gun ->
            val x = RIGHT_LEFT + i % columns * (width + GAP)
            val y = ALL_TOP + i / columns * (height + GAP)
            if (gun.inHand) box(x - 4f, y - 4f, width + 8f, height + 8f, ORANGE, 18f)
            box(x, y, width, height, if (runsLow(gun)) ALARM else FRAME, 14f)
            val side = min(width - 12f, height - 50f)
            icon(gun, x + (width - side) / 2, y + (height - 38f - side) / 2, side)
            if (gun.most > 0) label("${gun.left}", x + width / 2, y + height - 12f, 38f, INK, CENTER, bold = true, width = width - 12f)
        }
    }

    /** The game's picture of a weapon, or its name on a plain tile until there is one. */
    private fun Pen.icon(gun: Gun, x: Float, y: Float, side: Float) {
        if (picture("${gun.number}", x, y, side, side)) return
        val words = (NAMES[gun.number]?.first ?: "WEAPON").split(' ')
        val size = side / 4
        words.forEachIndexed { i, word ->
            label(word, x + side / 2, y + side / 2 + (i - (words.size - 1) / 2f) * size + size * .35f, size, INK, CENTER, bold = true, width = side)
        }
    }

    /** A plain drawing: the game shows no picture of the wrench. */
    private fun Pen.wrench(x: Float, y: Float, side: Float, color: Int) {
        val k = side / 100
        line(x + 17 * k, y + 85 * k, x + 49 * k, y + 51 * k, color, 15 * k)
        path.rewind()
        // The jaws are open to the upper right.
        for (i in 0..24) {
            val angle = Math.toRadians(-5.0 + i * 280 / 24)
            val px = x + (66 + 21 * cos(angle).toFloat()) * k
            val py = y + (34 + 21 * sin(angle).toFloat()) * k
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, 15 * k)
        canvas.drawPath(path, paint)
    }

    private fun name(gun: Gun): String {
        val (first, fifth) = NAMES[gun.number] ?: return "WEAPON"
        return when (gun.version) {
            1 -> first
            in 2..4 -> "$first V${gun.version}"
            5 -> fifth
            else -> "${LATER.getOrNull(gun.version - 6) ?: ""} $fifth".trim()
        }
    }

    private fun runsLow(gun: Gun) = gun.most > 0 && gun.left * 4 <= gun.most

    private fun colour(gun: Gun) = if (runsLow(gun)) RED else INK

    private companion object {
        const val WRENCH = 9

        /** What the game calls the things he holds that are no weapons, by their numbers. */
        val OTHERS = mapOf(
            WRENCH to "OMNIWRENCH", 11 to "HYPERSHOT", 18 to "REFRACTOR", 20 to "THE HACKER", 26 to "THE HACKER",
            30 to "TYHRRA-GUISE", 31 to "WARP PAD", 35 to "PDA",
        )

        const val GROUND = 0xff1d1108.toInt()
        const val FRAME = 0xff38220f.toInt()
        const val OFF = 0xff553619.toInt()
        const val ALARM = 0xff93261b.toInt()
        const val DIM = 0xffc4ae96.toInt()
        const val ORANGE = 0xffffa63d.toInt()
        const val GOLD = 0xffffd35c.toInt()
        const val CYAN = 0xff63dcff.toInt()
        const val RED = 0xffff6550.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val ALPHA = 0xff000000.toInt()
        const val SEEN = 0xfff0a540.toInt()
        const val UNSEEN = 0xff75624f.toInt()

        /** The two columns, and where the map and the list of weapons begin. */
        const val LEFT = 40f
        const val RIGHT_LEFT = 660f
        const val WIDTH = 580f
        const val MAP_TOP = 258f
        const val ALL_TOP = 312f
        const val BOTTOM = 776f
        const val GAP = 10f

        /** What the game calls its weapons, by their numbers: up to the fourth version, and from the fifth on. */
        val NAMES = mapOf(
            39 to ("SHOCK BLASTER" to "SHOCK CANNON"), 119 to ("NITRO LAUNCHER" to "NITRO ERUPTOR"),
            47 to ("N60 STORM" to "N90 HURRICANE"), 127 to ("PLASMA WHIP" to "QUANTUM WHIP"),
            55 to ("INFECTOR" to "INFECTO-BOMB"), 135 to ("SUCK CANNON" to "VORTEX CANNON"),
            71 to ("SPITTING HYDRA" to "TEMPEST"), 87 to ("AGENTS OF DOOM" to "AGENTS OF DREAD"),
            111 to ("FLUX RIFLE" to "SPLITTER RIFLE"), 63 to ("ANNIHILATOR" to "DECIMATOR"),
            103 to ("HOLO SHIELD GLOVE" to "ULTRASHIELD LAUNCHER"), 79 to ("DISC BLADE GUN" to "MULTI-DISC GUN"),
            95 to ("RIFT INDUCER" to "RIFT RIPPER"), 143 to ("QWACK-O-RAY" to "QWACK-O-BLITZER"),
            151 to ("RY3NO" to "RYNOCIRATOR"), 21 to ("MINITURRET GLOVE" to "MEGATURRET GLOVE"),
            17 to ("LAVA GUN" to "LIQUID NITROGEN GUN"), 22 to ("SHIELD CHARGER" to "TESLA BARRIER"),
            19 to ("BOUNCER" to "HEAVY BOUNCER"), 16 to ("PLASMA COIL" to "PLASMA STORM"),
        )

        /** What stands before the name of the sixth, the seventh and the eighth version. */
        val LATER = arrayOf("MEGA", "GIGA", "OMEGA")
    }
}
