// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Path
import java.util.Locale

/**
 * Sonic Unleashed: by day the clock, the rings and the boost, by night the Werehog's gauges beside the round map, and in a temple
 * the medals too. Each is there while the game shows it.
 */
internal class SonicUnleashedGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        fun has(vararg names: String) = names.all { it in pictures }
        val day = has("cp_sonic_06", "cp_sonic_03")
        val night = has("cp_ev_guage00", "cp_ev_guage01")
        if (day || has("cp_evil_05")) add(Item.Clock)
        if (day && has("cp_sonic_16")) add(Item.Rank)
        if (day && has("cp_sonic_04")) add(Item.Party)
        if (day && has("cp_sonic_10")) add(Item.Goal)
        if (has("cp_sonic_03", "cp_sonic_00")) add(Item.Money)
        if (has("cp_sonic_03", "cp_sonic_00") || night) add(Item.Energy)
        if (has("ui_sun_medals", "ui_moon_medals", "ecp_medal_num01", "ecp_medal_num02")) add(Item.Score)
        if (has("floor", "ring")) add(Item.Map)
    }

    /** Another part of the stage has another floor and else the same pictures, so all stay until that is there. */
    override fun beside(scene: Int, other: Int) = scene shr 16 == other shr 16
    override val ofMap get() = listOf(Field.Scene, Field.East, Field.North, Field.MapSide, Field.Turned)

    override val bar = BarColours(0xff12104a.toInt(), 0xfff2f6ff.toInt(), 0xff8ccfff.toInt())

    private val shape = Path()

    /** The slanted blue of the game's own plates. */
    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        for (i in STRIPES) slanted(stripe(i, bottom), top, 175f, bottom - top, 0x24304cd8, STRIPE_LEAN)
    }

    /** A box that leans to the right, as all plates of the game do: by [lean] of its height. */
    private fun Pen.slanted(x: Float, y: Float, w: Float, h: Float, color: Int, lean: Float = LEAN) {
        val over = h * lean
        shape.rewind()
        shape.moveTo(x + over, y)
        shape.lineTo(x + over + w, y)
        shape.lineTo(x + w, y + h)
        shape.lineTo(x, y + h)
        shape.close()
        fill(color)
        canvas.drawPath(shape, paint)
    }

    /** One behind digits, with a light edge above. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) {
        slanted(x, y, w, h, PLATE)
        box(x + h * LEAN, y, w, 3f, LINE, 0f)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    override fun Pen.draw(v: GamePanelFrame) {
        val parts = v.value(PARTS)
        val werehog = parts and HEALTH != 0
        // The game can have the clock of the night on its screen without the other gauges.
        val night = werehog || ("cp_sonic_06" !in pictures && "cp_evil_05" in pictures)
        val beside = parts and (MAP or MEDALS or HEALTH) != 0
        if (parts and MAP != 0) map(v)
        when {
            werehog -> vital(v)
            parts and BOOST != 0 -> if (beside) boost(v, LEFT, 520f, 56f) else boost(v, LEFT, 1280 - 2 * LEFT, 92f)
        }
        if (parts and MEDALS != 0) medals(v)
        if (night) {
            if (parts and CLOCK != 0) nightClock(v, if (parts and MEDALS != 0) at(330f) else top + 40)
        } else {
            if (parts and LIVES != 0) lives(v)
            if (parts and TARGET != 0) target(v)
            if (parts and MISSION != 0) mission(v)
            if (parts and CLOCK != 0) dayClock(v, if (beside) at(330f) else if (parts and (LIVES or TARGET or MISSION) != 0) at(222f) else top + 40, if (beside) 2.7f else 6f)
        }
    }

    // ---- Parts of the game's pictures ----

    /** A part of a picture of [across] by [down] pixels: from [u], [v], and so large, [k] units to a pixel. */
    private fun Pen.part(name: String, across: Int, down: Int, u: Float, v: Float, wide: Float, high: Float, x: Float, y: Float, k: Float, color: Int = 0) {
        canvas.save()
        canvas.clipRect(x, y, x + wide * k, y + high * k)
        pictures.draw(canvas, name, x - u * k, y - v * k, across * k, down * k, color)
        canvas.restore()
    }

    /** A time in the digits of the day. Its place is that of the first digit. */
    private fun Pen.dayDigits(text: String, x: Float, y: Float, k: Float, color: Int = 0) {
        var at = x
        for (ch in text) {
            when (ch) {
                '\'' -> part("cp_sonic_06", 128, 64, 5f, 45.5f, 12f, 10f, at, y, k, color)
                '"' -> part("cp_sonic_06", 128, 64, 28f, 45.5f, 14f, 10f, at, y, k, color)
                else -> (ch - '0').let { part("cp_sonic_06", 128, 64, it % 5 * 24.2f, if (it < 5) 11.5f else 29f, 24f, 17f, at, y, k, color) }
            }
            at += dayWidth(ch) * k
        }
    }

    private fun dayWidth(ch: Char) = when (ch) {
        '\'' -> 10f
        '"' -> 12f
        else -> 22f
    }

    private fun Pen.caption(text: String, x: Float, y: Float) = label(text, x, y, 34f, PALE, bold = true)

    // ---- Day ----

    private fun Pen.dayClock(v: GamePanelFrame, y: Float, k: Float) {
        val text = timeOf(v.value(TIME))
        val wide = text.sumOf { dayWidth(it).toDouble() }.toFloat() * k
        val icon = 20 * k * 0.8f
        val whole = wide + icon * 1.25f
        val x = if (k < 4) LEFT else (1280 - whole) / 2
        plate(x - 5 * k, y - 2 * k, whole + 6 * k, 20 * k)
        // The last ten seconds of a mission.
        slanted(x - 5 * k, y + 15 * k, whole + 6 * k, 3 * k, if (v.value(PARTS) and HURRY != 0) RED else BLUE)
        part("cp_sonic_03", 64, 64, 0f, 43f, 22f, 21f, x, y, k * 0.8f)
        dayDigits(text, x + icon * 1.25f, y, k)
    }

    private fun Pen.lives(v: GamePanelFrame) {
        val y = top + 36
        plate(LEFT + 60, y + 16, 250f, 84f)
        part("cp_sonic_04", 64, 64, 0f, 0f, 30f, 27f, LEFT, y - 4, 4.4f)
        dayDigits(v.value(LIFE_COUNT).toString(), LEFT + 150, y + 22, 4.2f)
    }

    private fun Pen.target(v: GamePanelFrame) {
        val y = top + 36
        val gone = v.value(MEDAL) == 3
        plate(560f, y + 16, 640f, 84f)
        when (v.value(MEDAL)) {
            0 -> part("cp_sonic_03", 64, 64, 43f, 1f, 20f, 18f, 560f, y, 5.4f)
            1 -> part("cp_sonic_03", 64, 64, 43f, 23f, 20f, 18f, 560f, y, 5.4f)
            2 -> part("cp_sonic_03", 64, 64, 25f, 44f, 18f, 19f, 565f, y, 5.4f)
            else -> part("cp_sonic_16", 32, 32, 0f, 0f, 21f, 20f, 556f, y, 5.2f)
        }
        dayDigits(timeOf(v.value(TARGET_TIME)), 690f, y + 24, 3.6f, if (gone) GONE else 0)
    }

    private fun Pen.mission(v: GamePanelFrame) {
        val y = top + 36
        plate(300f, y + 16, 700f, 84f)
        ring(330f, y - 4, 2.9f)
        dayDigits("%03d".format(Locale.ROOT, v.value(COUNT)), 480f, y + 24, 4f)
        slanted(752f, y + 24, 12f, 66f, INK_LIGHT, 0.4f)
        dayDigits("%03d".format(Locale.ROOT, v.value(GOAL)), 796f, y + 32, 3.3f)
    }

    /** The large one, or in a temple the small one that is there. */
    private fun Pen.ring(x: Float, y: Float, k: Float) {
        if ("cp_sonic_10" in pictures) part("cp_sonic_10", 256, 128, 3f, 19.5f, 41f, 44f, x, y, k)
        else part("cp_sonic_03", 64, 64, 1f, 1f, 31f, 31f, x, y, k * 1.4f)
    }

    private fun Pen.boost(v: GamePanelFrame, x: Float, wide: Float, high: Float) {
        val large = wide > 800
        val y = bottom - 34 - high
        val over = high * LEAN
        val rings = v.value(RINGS)
        val text = "%03d".format(Locale.ROOT, rings)
        // The rings.
        val k = if (large) 4.6f else 2.9f
        val up = y - 34 - 44 * k
        plate(x + 60, up + 14 * k, (if (large) 128 else 126) * k, 22 * k)
        ring(x, up, k)
        val color = if (rings == 0) RED else 0
        if ("cp_sonic_06" in pictures) dayDigits(text, x + 52 * k, up + 16.5f * k, k, color)
        else for ((i, ch) in text.withIndex()) (ch - '0').let {
            part("cp_sonic_00", 64, 64, 2f + it % 3 * 21, 12.5f + it / 3 * 13, 20f, 12f, x + (52 + i * 28) * k, up + 16.5f * k, k * 1.4f, color)
        }
        caption("RING ENERGY", if (large) x + 780 else x + 6, if (large) y - 26 else up - 22)
        // The gauge.
        val body = wide - over
        slanted(x, y, body, high, FRAME)
        box(x, y + high, body, 3f, LINE, 0f)
        val edge = if (large) 9f else 6f
        slanted(x + 2 * edge, y + edge, body - 4 * edge + 2 * edge * LEAN, high - 2 * edge, LINE)
        val cells = v.value(CELLS).coerceIn(1, 6)
        val inside = body - 6 * edge + 2.6f * edge * LEAN
        val pitch = inside / cells
        val full = v.value(ENERGY) / 1000f * cells
        for (i in 0 until cells) {
            val left = x + 3 * edge + i * pitch
            val w = pitch - (if (i < cells - 1) edge else 0f)
            slanted(left, y + 1.6f * edge, w, high - 3.2f * edge, EMPTY)
            val share = (full - i).coerceIn(0f, 1f)
            if (share >= 0.999f) {
                slanted(left, y + 1.6f * edge, w, high - 3.2f * edge, CYAN)
                slanted(left + w * .05f + over * .25f, y + high * .3f, w * .88f, high * .26f, INK_LIGHT)
            } else if (share > 0) slanted(left, y + 1.6f * edge, w * share, high - 3.2f * edge, BLUE)
        }
    }

    // ---- Night ----

    private fun Pen.nightClock(v: GamePanelFrame, y: Float) {
        caption("TIME", LEFT + 4, y + 26)
        val low = y + 52
        // The plate that ends in a claw.
        val k = 4.3f
        part("cp_evil_04", 64, 64, 0f, 0f, 8f, 24f, LEFT - 8, low, k)
        canvas.save()
        canvas.clipRect(LEFT - 8 + 8 * k, low, LEFT + 446, low + 24 * k)
        pictures.draw(canvas, "cp_evil_04", LEFT - 100, low, 64 * 300f, 64 * k)
        canvas.restore()
        part("cp_evil_04", 64, 64, 8f, 0f, 49f, 24f, LEFT + 446, low, k)
        // The clock is in two halves.
        part("cp_evil_05", 64, 64, 1f, 48f, 25f, 16f, LEFT, low - 2, 3.2f)
        part("cp_evil_05", 64, 64, 30f, 48f, 25f, 15f, LEFT, low - 2 + 16 * 3.2f, 3.2f)
        if (v.value(PARTS) and HURRY != 0) box(LEFT + 84, low + 86, 390f, 7f, RED, 0f)
        var at = LEFT + 92
        for (ch in timeOf(v.value(TIME))) {
            when (ch) {
                '\'' -> part("cp_evil_05", 64, 64, 35f, 32f, 9f, 8f, at, low + 14, K_NIGHT)
                '"' -> part("cp_evil_05", 64, 64, 48f, 32f, 13f, 8f, at, low + 14, K_NIGHT)
                else -> (ch - '0').let { part("cp_evil_05", 64, 64, it % 4 * 16f, it / 4 * 16f, 16f, 15.5f, at, low + 14, K_NIGHT) }
            }
            at += (if (ch == '\'') 7f else if (ch == '"') 11f else 13.5f) * K_NIGHT
        }
    }

    /** The two gauges between the game's claws. The lower one is there with nothing in it too. */
    private fun Pen.vital(v: GamePanelFrame) {
        val k = 3.1f
        val x = LEFT - 6
        val y = bottom - 30 - 54 * k
        caption("LIFE", x + 100, y + 14 * k)
        val from = x + 27 * k
        val until = x + (64 + MIDDLE + 35) * k
        channel(from, until, y + 24.5f * k, 9.5f * k, v.value(VITAL) / 1000f, GREEN, GREEN_LIGHT)
        channel(x + 23.5f * k, x + 95 * k, y + 37 * k, 5.5f * k, v.value(RAGE) / 1000f, GOLD, GOLD_LIGHT)
        val across = 64 * k
        pictures.draw(canvas, "cp_ev_guage00", x, y, across, across)
        // What is between them has the same in each column: the first one of the right part.
        canvas.save()
        canvas.clipRect(x + across, y, x + across + MIDDLE * k, y + 35 * k)
        pictures.draw(canvas, "cp_ev_guage01", x + across - 200, y, 64 * 400f, across)
        canvas.restore()
        part("cp_ev_guage01", 64, 64, 0f, 0f, 64f, 50f, x + across + MIDDLE * k, y, k)
        part("cp_ev_guage01", 64, 64, 0f, 52f, 57f, 12f, x + across, y + 35 * k, k)
    }

    private fun Pen.channel(from: Float, until: Float, y: Float, high: Float, share: Float, color: Int, light: Int) {
        box(from, y, until - from, high, EMPTY, 0f)
        if (share <= 0) return
        val wide = (until - from) * share.coerceAtMost(1f)
        box(from, y, wide, high, color, 0f)
        box(from, y + high * .2f, wide, high * .28f, light, 0f)
    }

    // ---- In a temple ----

    private fun Pen.medals(v: GamePanelFrame) {
        for ((i, name) in listOf("ui_sun_medals", "ui_moon_medals").withIndex()) {
            val y = top + 40 + i * grow(140f, 170f)
            plate(LEFT + 70, y + 26, 300f, 84f)
            part(name, 128, 64, 1f, 2f, 29f, 29f, LEFT, y, 4.6f)
            var at = LEFT + 170
            for (ch in v.value(if (i == 0) SUNS else MOONS).toString()) {
                val digit = ch - '0'
                if (digit == 9) part("ecp_medal_num02", 32, 32, 1f, 1f, 20f, 19f, at, y + 28, 4.2f)
                else part("ecp_medal_num01", 64, 64, 1f + digit % 3 * 21, 1f + digit / 3 * 21, 20f, 20f, at, y + 28, 4.2f)
                at += 78
            }
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame) {
        val k = MAP_RADIUS / RING_REACH
        disc(MAP_X, MIDDLE_Y, INSIDE * k, 0xff17103a.toInt())
        canvas.save()
        shape.rewind()
        shape.addCircle(MAP_X, MIDDLE_Y, INSIDE * k, Path.Direction.CW)
        canvas.clipPath(shape)
        canvas.rotate(v[Field.Turned] / 10f, MAP_X, MIDDLE_Y)
        val radius = v[Field.MapSide] / 100f
        pictures.draw(
            canvas, "floor", MAP_X - (v[Field.East] / 100f + radius) * k, MIDDLE_Y - (v[Field.North] / 100f + radius) * k,
            2 * radius * k, 2 * radius * k,
        )
        canvas.restore()
        canvas.save()
        canvas.rotate(v.value(RING_TURN) / 10f, MAP_X, MIDDLE_Y)
        picture("ring", MAP_X - MAP_RADIUS, MIDDLE_Y - MAP_RADIUS, 2 * MAP_RADIUS, 2 * MAP_RADIUS)
        canvas.restore()
        arrow(v.value(ARROW_TURN) / 10f, k)
    }

    /** His mark, as the game has it: an open tip and a small diamond below, white with a blue glow. */
    private fun Pen.arrow(turn: Float, k: Float) {
        canvas.save()
        canvas.rotate(turn, MAP_X, MIDDLE_Y)
        for (glow in 3 downTo 0) {
            val more = glow * 0.35f
            val color = if (glow == 0) INK_LIGHT else 0x501f6cff
            shape.rewind()
            for ((i, p) in ARROW.withIndex()) {
                val x = MAP_X + p.first * k * (1 + more * .3f)
                val y = MIDDLE_Y + p.second * k * (1 + more * .3f)
                if (i == 0 || i == TIP) shape.moveTo(x, y) else shape.lineTo(x, y)
                if (i == TIP - 1 || i == ARROW.size - 1) shape.close()
            }
            if (glow == 0) fill(color) else stroke(color, more * k)
            canvas.drawPath(shape, paint)
        }
        canvas.restore()
    }

    internal companion object {
        const val PARTS = 0
        const val TIME = 1
        const val TARGET_TIME = 2
        const val MEDAL = 3
        const val LIFE_COUNT = 4
        const val COUNT = 5
        const val GOAL = 6
        const val RINGS = 7
        const val CELLS = 8
        const val ENERGY = 9
        const val VITAL = 10
        const val RAGE = 11
        const val SUNS = 12
        const val MOONS = 13
        const val RING_TURN = 14
        const val ARROW_TURN = 15

        const val CLOCK = 1
        const val TARGET = 2
        const val LIVES = 4
        const val MISSION = 8
        const val BOOST = 0x10
        const val HEALTH = 0x20
        const val MEDALS = 0x40
        const val MAP = 0x80
        const val HURRY = 0x100

        /** Of thousandths of a second, as the game writes it. */
        fun timeOf(time: Int) = "%d'%02d\"%03d".format(Locale.ROOT, time / 60000, time / 1000 % 60, time % 1000)

        /** Where the left edge of a stripe of the ground is at [y]. It goes by the drawing alone, so that a stripe goes on from the panel's bar to the page. */
        fun stripe(i: Int, y: Float) = i * 350f + (848 - y) * STRIPE_LEAN - 260

        /** As many as a wide screen has room for. */
        private val STRIPES = -2..5
        private const val STRIPE_LEAN = 0.42f

        /** The arrow in units of the map: the open tip, and from [TIP] on the diamond. */
        private val ARROW = listOf(
            0f to -2.3f, 1.7f to 1.0f, 1.3f to 1.7f, 0f to -0.3f, -1.3f to 1.7f, -1.7f to 1.0f, 0f to 0.6f, 0.45f to 1.4f, 0f to 2.3f, -0.45f to 1.4f,
        )
        private const val TIP = 6

        private const val LEFT = 34f
        private const val LEAN = 0.55f
        private const val MIDDLE = 40f
        private const val K_NIGHT = 4.1f

        /** The ring's picture goes so far out in the units of the map, and what is seen of the floor so far. */
        private const val RING_REACH = 24f
        private const val INSIDE = 16.6f
        private const val MAP_X = 918f
        private const val MIDDLE_Y = 400f
        private const val MAP_RADIUS = 352f

        private const val NIGHT = 0xff12104a.toInt()
        private const val PLATE = 0xff2b2d78.toInt()
        private const val FRAME = 0xff2c2b66.toInt()
        private const val LINE = 0xff6fb4ea.toInt()
        private const val EMPTY = 0xff0b0a20.toInt()
        private const val BLUE = 0xff1a86e4.toInt()
        private const val CYAN = 0xff4fd8ec.toInt()
        private const val INK_LIGHT = 0xfff4ffff.toInt()
        private const val PALE = 0xffb9d4ff.toInt()
        private const val RED = 0xffff3a30.toInt()
        private const val GONE = 0xff8f97b8.toInt()
        private const val GREEN = 0xff18b848.toInt()
        private const val GREEN_LIGHT = 0xff6cf08c.toInt()
        private const val GOLD = 0xffe09a10.toInt()
        private const val GOLD_LIGHT = 0xffffe070.toInt()
    }
}
