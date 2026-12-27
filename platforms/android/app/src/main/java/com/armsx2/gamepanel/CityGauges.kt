// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.Shader
import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** The Grand Theft Auto games: a street map with the way taken, the time, money, stars, health, armour and speed. */
internal class CityGauges(private val game: PanelGame) : GameGauges() {
    /** What tells the cities apart in the drawing. */
    private class Look(
        val name: String, val accent: Int, val ground: Int, val cash: Int, val clock: Int, val armour: Int = 0xffb3cedf.toInt(),
        val health: Int = 0xffee6460.toInt(), val rim: Int = Pen.INK, val land: Int = 0xff273337.toInt(), val title: Int = accent,
        /** The name in the game's own lettering: its capitals, the space between words and the one after a letter. */
        val lettering: String = name, val space: Int = 17, val gap: Int = 1,
    )

    private val look = when (game) {
        PanelGame.LibertyCity -> Look("Liberty City", 0xffffaa61.toInt(), 0xff32251e.toInt(), cash = 0xff8eafd6.toInt(),
            clock = 0xfff1d6a6.toInt(), health = 0xffffaa61.toInt(), rim = Pen.BLACK, lettering = "LIBERTY CITY", gap = 3)
        PanelGame.ViceCity -> Look("Vice City", 0xffff84c9.toInt(), 0xff361940.toInt(), cash = 0xff62dfb4.toInt(),
            clock = 0xff78dcfc.toInt(), armour = 0xff78dcfc.toInt(), health = 0xffff84c9.toInt(), rim = 0xffff84c9.toInt(), gap = -4)
        PanelGame.LibertyStories -> Look("Liberty City Stories", 0xffffcf65.toInt(), 0xff26263b.toInt(), cash = 0xff68b77d.toInt(),
            clock = Pen.GOLD, land = 0xff343647.toInt(), lettering = "LIBERTY CITY STORIES", space = 10)
        else -> Look("San Andreas", 0xff64e2ab.toInt(), 0xff1c3027.toInt(), cash = 0xff68b77d.toInt(), clock = Pen.INK, title = Pen.INK)
    }
    private val sanAndreas = game == PanelGame.SanAndreas || game == PanelGame.SanAndreas3
    private val libertyStories = game == PanelGame.LibertyStories

    /** What lies on the map: the markers with an icon, those without one, and the player's arrow. */
    enum class Layer { Icons, Plain, Player }

    /** The layers from the lowest to the highest, as the game has them. */
    val layers = if (sanAndreas) listOf(Layer.Icons, Layer.Plain, Layer.Player) else listOf(Layer.Icons, Layer.Player, Layer.Plain)

    override val mapColumns: Int get() = if (sanAndreas) 12 else 8

    /** The game keeps its radar until the streets are on the panel. */
    override fun draws(pictures: Pictures): Set<Item> = setOfNotNull(Item.Health, Item.Money, Item.Wanted, Item.Clock,
        Item.Ammunition.takeIf { sanAndreas }, Item.Map.takeIf { pictures.hasStreets })

    // ---- The game's lettering ----------------------------------------------------------------

    /** The fonts become white shapes that take any colour. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name != "font1" && name != "font2" && name != "hudnumbers") return
        for (i in pixels.indices) {
            val red = (pixels[i] ushr 16) and 255
            val alpha = when {
                // Liberty City Stories keeps the shape in the colour and leaves the alpha at 0.
                name == "hudnumbers" -> if (red <= 64) 0 else (red * 255 / 166).coerceAtMost(255)
                libertyStories -> red
                else -> pixels[i] ushr 24
            }
            pixels[i] = if (alpha < 40) 0 else (alpha shl 24) or 0xffffff
        }
    }

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val made = HashMap<String, Bitmap>()
        for (name in arrayOf("map", "marks", "radar_north", "radardisc")) textures[name]?.let { made[name] = it }
        val face = textures["font1"] ?: return made
        made["title"] = title(textures["font2"] ?: face)
        val numbers = textures["hudnumbers"]
        if (!libertyStories || numbers != null) made["digits"] = digits(face, numbers)
        if (game == PanelGame.LibertyCity || game == PanelGame.ViceCity) {
            made["heart"] = cell(face, 11, 5)
            made["shield"] = cell(face, 11, 3)
        }
        if (sanAndreas || game == PanelGame.ViceCity) made["star"] = cell(face, 13, 3)
        return made
    }

    /** One character's place in a font of 16 to a row. */
    private fun cell(font: Bitmap, column: Int, row: Int): Bitmap {
        val w = font.width / 16
        val h = w * 5 / 4
        return if (game == PanelGame.LibertyCity) Bitmap.createBitmap(font, w * column, h * row + 3, 29, 33)
        else Bitmap.createBitmap(font, w * column, h * row, w, h)
    }

    private fun letter(font: Bitmap, ch: Char) = cell(font, (ch - ' ') % 16, (ch - ' ') / 16)

    private fun trim(image: Bitmap, sidesOnly: Boolean = false): Bitmap {
        val pixels = IntArray(image.width * image.height)
        image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
        val bounds = Rect()
        for (i in pixels.indices) {
            if (pixels[i] ushr 24 != 0) bounds.union(i % image.width, i / image.width, i % image.width + 1, i / image.width + 1)
        }
        if (bounds.isEmpty) return image
        if (sidesOnly) {
            bounds.top = 0
            bounds.bottom = image.height
        }
        return Bitmap.createBitmap(image, bounds.left, bounds.top, bounds.width(), bounds.height())
    }

    /** The city's name, set letter by letter and scaled to the height of its line, at the right of a 512 x 64 strip. */
    private fun title(font: Bitmap): Bitmap {
        val line = blank(840, 40)
        val canvas = Canvas(line)
        var x = 0
        for (ch in look.lettering) {
            if (ch == ' ') {
                x += look.space
                continue
            }
            val part = trim(letter(font, ch), sidesOnly = true)
            canvas.drawBitmap(part, x.toFloat(), 0f, null)
            x += part.width + look.gap
        }
        val name = trim(line)
        val width = (name.width * 82 / name.height).coerceIn(1, 512)
        return blank(512, 64).also { Canvas(it).drawBitmap(name, null, Rect(512 - width, 2, 512, 62), Paint(Paint.FILTER_BITMAP_FLAG)) }
    }

    private fun digits(font: Bitmap, numbers: Bitmap?): Bitmap {
        val sheet = blank(DIGITS.characters.length * DIGITS.width, DIGITS.height)
        val canvas = Canvas(sheet)
        val filter = Paint(Paint.FILTER_BITMAP_FLAG)
        DIGITS.characters.forEachIndexed { i, ch ->
            val part = when {
                numbers != null && ch != '$' -> Bitmap.createBitmap(numbers, i % 8 * 16 + 1, i / 8 * 17, 12, 16)
                // These fonts have a second, taller set of digits in this row.
                (sanAndreas || game == PanelGame.ViceCity) && ch.isDigit() -> cell(font, i, 9)
                else -> letter(font, ch)
            }
            val halfWidth = if (ch == ':') 6 else 14
            val halfHeight = if (ch == ':') 10 else 16
            val x = DIGITS.width * i + DIGITS.width / 2
            canvas.drawBitmap(trim(part), null, Rect(x - halfWidth, 20 - halfHeight, x + halfWidth, 20 + halfHeight), filter)
        }
        return sheet
    }

    // ---- The way taken, and a place marked on it -----------------------------------------------

    private val xs = IntArray(1024)
    private val ys = IntArray(xs.size)
    private var routeStart = 0
    private var routeSize = 0
    private var marked = false
    private var markEast = 0
    private var markNorth = 0
    private var zoom = 1

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val x = v[Field.East]
        val y = v[Field.North]
        if (routeSize > 0) {
            val end = (routeStart + routeSize - 1) % xs.size
            val moved = hypot((x - xs[end]).toFloat(), (y - ys[end]).toFloat())
            if (moved < 13f) return false
            // 80 metres between two samples is not travel: a new scene, or an interior somewhere else on the map.
            if (moved > 800f) routeSize = 0
        }
        val i = (routeStart + routeSize) % xs.size
        xs[i] = x
        ys[i] = y
        if (routeSize < xs.size) routeSize++ else routeStart = (routeStart + 1) % xs.size
        return true
    }

    override fun reset() {
        routeSize = 0
        marked = false
    }

    // ---- Drawing ---------------------------------------------------------------------------------

    private val dusk = Paint().apply {
        shader = LinearGradient(140f, 0f, 980f, GamePanelFit.HEIGHT, look.ground, Pen.BLACK, Shader.TileMode.CLAMP)
    }

    override val bar = BarColours(look.ground, Pen.INK, look.accent)

    override fun Pen.ground() = canvas.drawPaint(dusk)

    override fun Pen.draw(v: GamePanelFrame) {
        // The map is as large as there is height for it, and leaves the rest of the width to the column beside it.
        val radius = grow(310f, 372f)
        val cx = 30 + radius
        val cy = grow(20f, -97f) + radius
        val edge = cx + radius
        enlarged(radius / RADAR, RADAR_X, RADAR_Y, cx, cy) { radar(v) }
        val vitals = grow(647f, 674f)
        vital("heart", v[Field.Health], cx - 14, vitals, look.health)
        vital("shield", v[Field.Armour], edge - 4, vitals, look.armour)
        legend(v, edge - 4, 70 * radius / RADAR)
        val column = edge + 38
        onTap(left, top, column - 18 - left, bottom - top) { held ->
            if (held) {
                marked = !marked
                markEast = v[Field.East]
                markNorth = v[Field.North]
            } else {
                zoom = (zoom + 1) % 3
            }
        }

        val width = RIGHT - column
        // Two of the names fill all of the picture, and the others only its right part.
        val wide = if (sanAndreas || game == PanelGame.ViceCity) 520f else width + 3
        val high = wide * .164f
        if (picture("title", RIGHT - wide + 5, at(37f) + 6, wide, high, Pen.BLACK)) picture("title", RIGHT - wide, at(37f), wide, high, look.title)
        else label(look.name, RIGHT, at(100f), 56f, look.title, Pen.RIGHT, bold = true, width = width)

        val clock = v[Field.Hour].toString().padStart(2, '0') + ":" + v[Field.Minute].toString().padStart(2, '0')
        digits(clock, RIGHT, at(150f), 92f * tall, look.clock, width)
        val money = v[Field.Money]
        digits(if (money < 0) "-$" + -money.toLong() else "$" + money.toString().padStart(8, '0'),
            RIGHT, at(262f), grow(92f, 102f), if (money < 0) Pen.ORANGE else look.cash, width)
        for (i in 0..5) {
            val x = column + 2 + i * (width - 72) / 5
            val y = at(380f)
            val color = if (i >= 6 - v[Field.Wanted]) 0xffffcb54.toInt() else 0xff57545a.toInt()
            if (picture("star", x + 4, y + 5, 68f, 67f, Pen.BLACK)) picture("star", x, y, 68f, 67f, color)
            else label("★", x, y + 58, 70f, color, bold = true)
        }
        line(column, at(478f), RIGHT, at(478f), look.accent, 4f)
        if (v[Field.Vehicle] != 0) vehicle(v, column) else onFoot(v, column)
    }

    private fun Pen.vehicle(v: GamePanelFrame, column: Float) {
        val speed = if (GamePanel.miles) (v[Field.Speed] * 0.621371).roundToInt() else v[Field.Speed]
        digits(speed.toString(), RIGHT - 160, at(510f), 132f * tall, Pen.INK, RIGHT - 160 - column)
        label(if (GamePanel.miles) "MPH" else "KM/H", RIGHT, at(610f), 54f, look.accent, Pen.RIGHT, bold = true)
        onTap(column - 18, top, right - column + 18, bottom - top) { GamePanel.toggleMiles() }
        // A vehicle starts with a condition of 1000.
        val condition = (v[Field.Condition] / 10f).roundToInt().coerceIn(0, 100)
        val color = if (condition < 26) Pen.ORANGE else look.accent
        label("VEHICLE", column, at(715f), 30f * tall, Pen.DIM, bold = true)
        label("$condition%", RIGHT, at(715f), 38f * tall, align = Pen.RIGHT, bold = true)
        box(column, at(736f), RIGHT - column, 24f * tall, Pen.RULE, 0f)
        box(column, at(736f), (RIGHT - column) * condition / 100, 24f * tall, color, 0f)
    }

    private fun Pen.onFoot(v: GamePanelFrame, column: Float) {
        val armed = v[Field.Clip] >= 0
        label("ON FOOT", RIGHT, at(if (armed) 578f else 620f), 72f * tall, align = Pen.RIGHT, bold = true)
        if (!armed) {
            label("NORTH UP   /   TRAIL", RIGHT, at(715f), 30f * tall, look.accent, Pen.RIGHT, bold = true)
            return
        }
        val single = v[Field.Reserve] < 0
        label(if (single) "ROUNDS" else "CLIP   /   SPARE", RIGHT, at(660f), 28f * tall, Pen.DIM, Pen.RIGHT, bold = true)
        label(if (single) "${v[Field.Clip]}" else "${v[Field.Clip]} / ${v[Field.Reserve]}", RIGHT, at(745f), 80f * tall, look.accent,
            Pen.RIGHT, bold = true, width = RIGHT - column)
    }

    /** The game's digits, up to the edge at the [right] and at most so wide. */
    private fun Pen.digits(s: String, right: Float, y: Float, height: Float, color: Int, width: Float) {
        val step = min(height * 0.71f, width / s.length)
        val x = right - step * s.length
        if (pictures.text(canvas, DIGITS, s, x + 5, y + 7, step, height, Pen.BLACK)) pictures.text(canvas, DIGITS, s, x, y, step, height, color)
        else label(s, right, y + height * 0.85f, height, color, Pen.RIGHT, bold = true, width = width)
    }

    /** The heart or the shield with its number, in half of the room below the map. */
    private fun Pen.vital(icon: String, value: Int, right: Float, y: Float, color: Int) {
        val high = grow(66f, 109f)
        digits(value.toString().padStart(3, '0'), right, y, high, color, Float.MAX_VALUE)
        enlarged(high / 79, 0f, 0f, right - grow(222f, 344f), y) {
            if (picture(icon, 5f, 6f, 68f, 79f, Pen.BLACK)) picture(icon, 0f, 0f, 68f, 79f, color)
            else if (icon == "heart") heart(color) else shield(color)
        }
    }

    /** Drawn, because phones have the character as an emoji, in a red of its own. */
    private fun Pen.heart(color: Int) {
        path.rewind()
        path.moveTo(33f, 71f)
        path.cubicTo(22f, 59f, 2f, 45f, 2f, 25f)
        path.cubicTo(2f, 4f, 26f, 0f, 33f, 18f)
        path.cubicTo(40f, 0f, 64f, 4f, 64f, 25f)
        path.cubicTo(64f, 45f, 44f, 59f, 33f, 71f)
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.shield(color: Int) {
        path.rewind()
        path.moveTo(5f, 17f)
        path.lineTo(33f, 7f)
        path.lineTo(61f, 17f)
        path.quadTo(61f, 54f, 33f, 69f)
        path.quadTo(5f, 54f, 5f, 17f)
        fill(color)
        canvas.drawPath(path, paint)
        line(33f, 21f, 33f, 53f, Pen.BLACK, 5f)
    }

    /** What a tap and a hold on the map do, how long a way is on it, and how far it is to the pin. */
    private fun Pen.legend(v: GamePanelFrame, right: Float, way: Float) {
        val first = grow(750f, 852f)
        val second = grow(786f, 896f)
        val until = right - 108 * tall
        label(I18n.get("secondScreen.gauges.tapZoom"), 40f, first, 28f * tall, bold = true, width = until - way - 60)
        line(until - way, first - 11, until, first - 11, look.accent, 5f)
        for (x in floatArrayOf(until - way, until)) line(x, first - 20, x, first - 2, look.accent, 4f)
        label("${metres(zoom) / 4} m", right, first, 34f * tall, align = Pen.RIGHT, bold = true)

        val hold = I18n.get(if (marked) "secondScreen.gauges.holdClear" else "secondScreen.gauges.holdPin")
        label(hold, 40f, second, 28f * tall, bold = true, width = right - 160 * tall - 60)
        if (!marked) return
        val away = "${(hypot((markEast - v[Field.East]).toFloat(), (markNorth - v[Field.North]).toFloat()) / 10).roundToInt()} m"
        label(away, right, second, 34f * tall, align = Pen.RIGHT, bold = true)
        enlarged(.7f * tall, 0f, 0f, right - 142 * tall, second - 12 * tall) { pin(0f, 0f) }
    }

    private fun Pen.pin(x: Float, y: Float) {
        disc(x, y, 25f, Pen.BLACK)
        disc(x, y, 19f, 0xfffa4046.toInt())
        disc(x, y, 8f, Pen.INK)
    }

    /** Metres from the middle of the map to its rim. */
    private fun metres(zoom: Int) = 160 shl zoom

    private fun Pen.radar(v: GamePanelFrame) {
        // Units of the drawing to a decimetre.
        val k = 28f / metres(zoom)
        val cx = RADAR_X
        val cy = RADAR_Y
        val east = v[Field.East]
        val north = v[Field.North]
        disc(cx, cy + 5, RADAR, Pen.BLACK)
        disc(cx, cy, 317f, look.rim)
        disc(cx, cy, 308f, Pen.BLACK)
        disc(cx, cy, 289f, look.land)
        canvas.save()
        path.rewind()
        path.addCircle(cx, cy, 289f, Path.Direction.CW)
        canvas.clipPath(path)
        if (!pictures.streets(canvas, cx, cy, 290f, east, north, k)) {
            for (i in -5..5) {
                val x = cx + i * 70 - (east * k) % 70
                val y = cy + i * 70 + (north * k) % 70
                line(x, 55f, x, 663f, Pen.RULE)
                line(48f, y, 674f, y, Pen.RULE)
            }
        }
        if (routeSize > 1) {
            path.rewind()
            for (i in 0 until routeSize) {
                val j = (i + routeStart) % xs.size
                val x = cx + (xs[j] - east) * k
                val y = cy - (ys[j] - north) * k
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            stroke(Pen.BLACK, 13f)
            paint.strokeJoin = Paint.Join.ROUND
            canvas.drawPath(path, paint)
            stroke(look.accent, 7f)
            canvas.drawPath(path, paint)
        }
        if (marked) {
            val dx = (markEast - east).toFloat()
            val dy = (north - markNorth).toFloat()
            // A mark beyond the rim stays on it, in its direction.
            val scale = min(k, 259f / max(1f, hypot(dx, dy)))
            line(cx, cy, cx + dx * scale, cy + dy * scale, 0xaaffffff.toInt(), 3f)
            pin(cx + dx * scale, cy + dy * scale)
        }
        canvas.restore()
        picture("radardisc", cx - RADAR, cy - RADAR, 2 * RADAR, 2 * RADAR)
        disc(cx, 68f, 35f, Pen.BLACK)
        if (!picture("radar_north", cx - 27, 41f, 54f, 54f)) label("N", cx, 82f, 40f, align = Pen.CENTER, bold = true)

        for (layer in layers) {
            if (layer == Layer.Player) {
                player(cx, cy, v[Field.Facing])
                continue
            }
            // The first markers go on top.
            for (i in v[Field.Nearby] - 1 downTo 0) {
                val marker = Marker(v, i)
                if (marker.hasIcon != (layer == Layer.Icons)) continue
                val dx = (marker.east - east) * k
                val dy = (north - marker.north) * k
                val distance = hypot(dx, dy)
                if (marker.near && distance > 289f) continue
                val scale = min(1f, 289f / max(1f, distance))
                marker(marker, cx + dx * scale, cy + dy * scale)
            }
        }
    }

    /** A marker of the game's radar: its icon, or for one without a square, or a triangle that points up or down. */
    private fun Pen.marker(marker: Marker, x: Float, y: Float) {
        if (marker.hasIcon) {
            if (!pictures.icon(canvas, marker.icon, mapColumns, x - ICON / 2, y - ICON / 2, ICON)) {
                disc(x, y, 15f, Pen.BLACK)
                disc(x, y, 11f, marker.color)
            }
            return
        }
        // The game's icons are 16 of its pixels wide.
        val pixel = ICON / 16
        val size = marker.size * pixel
        if (marker.form == MarkerForm.Square) {
            square(x, y, size + pixel, Pen.BLACK)
            square(x, y, size, marker.color)
        } else {
            val up = if (marker.form == MarkerForm.Above) -1f else 1f
            triangle(x, y, (size + 3 * pixel) * up, Pen.BLACK)
            triangle(x, y, (size + pixel) * up, marker.color)
        }
    }

    private fun Pen.square(x: Float, y: Float, size: Float, color: Int) =
        box(x - size, y - size, 2 * size, 2 * size, color, 0f)

    /** A triangle around a point, pointing up with a negative [size] and down with a positive one. */
    private fun Pen.triangle(x: Float, y: Float, size: Float, color: Int) {
        path.rewind()
        path.moveTo(x, y + size)
        path.lineTo(x - size, y - size * 0.8f)
        path.lineTo(x + size, y - size * 0.8f)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** The player, as an arrow the way he faces: [facing] degrees clockwise from north. */
    private fun Pen.player(x: Float, y: Float, facing: Int) {
        canvas.save()
        canvas.rotate(facing.toFloat(), x, y)
        path.rewind()
        path.moveTo(x, y - 24)
        path.lineTo(x + 16, y + 17)
        path.lineTo(x, y + 9)
        path.lineTo(x - 16, y + 17)
        path.close()
        stroke(Pen.BLACK, 12f)
        paint.strokeJoin = Paint.Join.ROUND
        canvas.drawPath(path, paint)
        stroke(Pen.INK, 5f)
        canvas.drawPath(path, paint)
        fill(look.accent)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    private companion object {
        /** The middle of the map and its radius with the rim, before it is enlarged, and the size of an icon on it. */
        const val RADAR_X = 357f
        const val RADAR_Y = 362f
        const val RADAR = 324f
        const val ICON = 52f

        /** The right edge of the column beside the map. */
        const val RIGHT = 1236f

        val DIGITS = Sheet("digits", "0123456789:$", 12, 32, 40)
    }
}
