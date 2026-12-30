// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.min

/**
 * Ratchet & Clank, in the look of the game's own menus: the planet's map as he uncovers it, his nanotech, his bolts, the
 * weapon he has chosen with its rounds, and all of his weapons.
 */
internal class RatchetClankGauges : GameGauges() {
    /** Whether the map shows only what is near the player. */
    private var near = false

    /** The map, which is the first of the game's pictures in memory. */
    override val changing get() = GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame): Int = RatchetClankFrame(v).unexplored + 1

    /** The map comes with the ground he has seen in white and the rest of it in grey. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name != "area") return
        for (i in pixels.indices) if (pixels[i] != 0) pixels[i] = if (pixels[i] == WHITE) SEEN else UNSEEN
    }

    override val bar = BarColours(GROUND, INK, ORANGE)

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("full" in pictures && "empty" in pictures) add(Item.Health)
        if ("bolt" in pictures) add(Item.Money)
        if ("$BOMB_GLOVE" in pictures) add(Item.Weapon)
    }

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = RatchetClankFrame(v)
        map(v)
        val guns = List(panel.weapons) { Gun(v, it) }
        // Clank on his own has no weapons, and more room for the rest.
        val alone = panel.held == 0 && guns.isEmpty()
        nanotech(v, if (alone) pick(600f, 780f) else pick(124f, 240f), if (alone || high) 4 else 8)
        bolts(panel.money, if (alone) pick(636f, 694f) else pick(160f, 154f), if (alone) pick(140f, 204f) else pick(92f, 112f))
        if (panel.held != 0) hand(panel.held, guns.find { it.inHand })
        all(guns)
    }

    /** One of the frames that all of the game's menus are made of: a bright edge around a dark plate with fine lines. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, color: Int = PLATE) {
        box(x, y, w, h, EDGE, 6f)
        box(x + 5f, y + 5f, w - 10f, h - 10f, INNER, 3f)
        box(x + 8f, y + 8f, w - 16f, h - 16f, color, 2f)
        if (color != PLATE) return
        var at = y + 14f
        while (at < y + h - 10f) {
            line(x + 9f, at, x + w - 9f, at, STRIPE, 2f)
            at += 8f
        }
    }

    private fun Pen.map(v: GamePanelFrame) {
        val panel = RatchetClankFrame(v)
        val left = MAP_LEFT
        val width = pick(580f, 680f)
        val title = pick(24f, -98f)
        val titleHeight = pick(76f, 92f)
        plate(left, title, width, titleHeight)
        label(PLANETS.getOrElse(panel.scene) { "" }, left + width / 2, title + pick(54f, 66f), pick(44f, 56f), INK, CENTER, bold = true, width = width - 60f)

        val top = title + titleHeight + GAP
        val bottom = pick(776f, 898f)
        val right = left + width
        plate(left, top, width, bottom - top, SEA)
        onTap(left, top, width, bottom - top) { near = !near }
        val centre = (left + right) / 2
        val middle = (top + bottom) / 2
        canvas.save()
        canvas.clipRect(left + 8f, top + 8f, right - 8f, bottom - 8f)
        // Units to a pixel of the map, and the player's place from the map's centre.
        val k = if (near) pick(3f, 3.4f) else (min(width, bottom - top) - 16f) / 512
        val east = panel.east * k / 100
        val south = -panel.north * k / 100
        val x = if (near) centre - east else centre
        val y = if (near) middle - south else middle
        // The game's grid moves with its map.
        val square = 32 * k
        for (i in 0..(width / square).toInt() + 1) {
            val at = left + (x - left) % square + (i - 1) * square
            line(at, top, at, bottom, GRID, 3f)
        }
        for (i in 0..((bottom - top) / square).toInt() + 1) {
            val at = top + (y - top) % square + (i - 1) * square
            line(left, at, right, at, GRID, 3f)
        }
        pictures.around(canvas, "area", x, y, k)
        label(I18n.get("secondScreen.gauges.tapZoom"), left + 24f, bottom - 24f, pick(26f, 28f), DARK, bold = true, width = pick(250f, 330f))
        enlarged(pick(1f, 1.2f), x + east, y + south) { arrow(x + east, y + south, panel.facing.toFloat()) }
        canvas.restore()
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 24f)
        path.lineTo(x + 17f, y + 17f)
        path.lineTo(x, y + 8f)
        path.lineTo(x - 17f, y + 17f)
        path.close()
        stroke(DARK, 9f)
        canvas.drawPath(path, paint)
        fill(ORANGE)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** His orbs, in one row up to [inOne] of them and in two for more. */
    private fun Pen.nanotech(v: GamePanelFrame, height: Float, inOne: Int) {
        val panel = RatchetClankFrame(v)
        val x = columnLeft
        val y = pick(24f, -98f)
        plate(x, y, columnWidth, height)
        val most = panel.capacity.coerceIn(1, 8)
        val rows = if (most > inOne || height > columnWidth * .9f) 2 else 1
        val columns = (most + rows - 1) / rows
        val side = min((columnWidth - 30f) / columns, (height - 20f) / rows)
        for (i in 0 until most) {
            // The last row of five has one of them.
            val inRow = if (i / columns == rows - 1) most - columns * (rows - 1) else columns
            val left = x + (columnWidth - inRow * side) / 2 + i % columns * side
            val up = y + (height - rows * side) / 2 + i / columns * side
            val full = i < panel.health
            if (!picture(if (full) "full" else "empty", left, up, side, side)) disc(left + side / 2, up + side / 2, side * .38f, if (full) INK else ORB)
        }
    }

    private fun Pen.bolts(count: Int, y: Float, height: Float) {
        val x = columnLeft
        plate(x, y, columnWidth, height)
        val side = min(height - 16f, 120f)
        picture("bolt", x + columnWidth - side - 14f, y + (height - side) / 2, side, side)
        val size = min(height * .67f, 100f)
        label("%,d".format(Locale.US, count), x + columnWidth - side - 26f, y + height / 2 + size * .36f, size, INK, RIGHT, bold = true, width = columnWidth - side - 60f)
    }

    /** What he has chosen. It stays the same while he swings the wrench. */
    private fun Pen.hand(item: Int, gun: Gun?) {
        val x = columnLeft
        val y = pick(264f, 278f)
        val height = pick(196f, 236f)
        plate(x, y, columnWidth, height)
        val side = height - 32f
        picture("$item", x + 16f, y + 16f, side, side)
        if (gun == null || gun.most <= 0) return
        val right = x + columnWidth - 24f
        val room = columnWidth - side - 60f
        val canister = pick(150f, 120f)
        picture("rounds$item", right - canister, y + (height - canister) / 2, canister, canister)
        val numbers = room - canister - 6f
        label("${gun.left}", right - canister - 10f, y + height * .56f, pick(116f, 124f), if (gun.left > 0) INK else RED, RIGHT, bold = true, width = numbers)
        label("/ ${gun.most}", right - canister - 10f, y + height * .86f, pick(50f, 56f), DIM, RIGHT, bold = true, width = numbers)
    }

    /** All his weapons in the order of the game's own menu, on squares as large as there is room for. */
    private fun Pen.all(guns: List<Gun>) {
        if (guns.isEmpty()) return
        val x = columnLeft
        val top = pick(472f, 526f)
        val height = pick(776f, 898f) - top
        plate(x, top, columnWidth, height)
        val columns = if (guns.size > 8) 5 else if (guns.size > 3) (guns.size + 1) / 2 else guns.size
        val rows = (guns.size + columns - 1) / columns
        val cell = (columnWidth - 28f) / columns
        val row = (height - 24f) / rows
        // Under an icon is room for what is left of its rounds.
        val number = pick(32f, 36f)
        val side = min(cell - 14f, row - number - 8f).coerceAtMost(pick(150f, 170f))
        guns.forEachIndexed { i, gun ->
            val left = x + 14f + i % columns * cell + (cell - side) / 2
            val up = top + 12f + i / columns * row + (row - side - number - 4f) / 2
            if (gun.inHand) box(left - 6f, up - 6f, side + 12f, side + 12f, GOLD, 4f)
            if (!picture("${gun.number}", left, up, side, side)) box(left, up, side, side, ORB, 4f)
            if (gun.most > 0) label("${gun.left}", left + side / 2, up + side + number, number, if (gun.left > 0) INK else RED, CENTER, bold = true, width = cell - 8f)
        }
    }

    private companion object {
        const val BOMB_GLOVE = 10

        /** As the game names them on the way there, by the numbers of its levels. */
        val PLANETS = arrayOf(
            "Planet Veldin", "Planet Novalis", "Planet Aridia", "Planet Kerwan", "Planet Eudora", "Planet Rilgar", "Blarg Station",
            "Planet Umbris", "Planet Batalia", "Planet Gaspar", "Planet Orxon", "Planet Pokitaru", "Planet Hoven", "Gemlik Base",
            "Planet Oltanis", "Planet Quartu", "Planet Kalebo III", "Drek's Fleet", "Planet Veldin",
        )

        const val GROUND = 0xff10121b.toInt()
        const val EDGE = 0xff8c8c63.toInt()
        const val INNER = 0xff3c3d30.toInt()
        const val PLATE = 0xff0a0c18.toInt()
        const val STRIPE = 0xff161a2c.toInt()
        const val SEA = 0xff4d8ea1.toInt()
        const val GRID = 0xff3b7487.toInt()
        const val SEEN = 0xffdcdcd6.toInt()
        const val UNSEEN = 0xff5b6266.toInt()
        const val DARK = 0xff10202a.toInt()
        const val INK = 0xffa3b6ff.toInt()
        const val DIM = 0xff7d8dd0.toInt()
        const val ORB = 0xff3c3a78.toInt()
        const val ORANGE = 0xffffa020.toInt()
        const val GOLD = 0xffffe08a.toInt()
        const val RED = 0xffff6a5c.toInt()
        const val WHITE = 0xffffffff.toInt()

        const val MAP_LEFT = 30f
        const val GAP = 12f

        /** The column beside the map, which is wider in a high page. */
        val Pen.columnLeft get() = pick(626f, 726f)
        val Pen.columnWidth get() = pick(624f, 524f)
    }
}
