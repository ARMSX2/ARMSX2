// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.util.SparseArray
import java.util.Locale
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * How one game's gauges look. A game with a panel is a folder in panels/ with its reader, one of these, and a Panel.def.
 *
 * The drawing is laid out for [GamePanelFit.WIDTH] by [GamePanelFit.HEIGHT] units and takes the height there is, either with
 * [Pen.at], [Pen.tall] and [Pen.grow] or with a second arrangement and [Pen.pick]. It has to look finished without any of its
 * pictures, because a game has them in memory only in some scenes. Captions of the instruments stay in English, as in the US
 * versions of the games they belong to; what ARMSX2 itself says goes through I18n.
 */
internal abstract class GameGauges {
    /** Whether the page can draw from the identified disc alone between valid readings. */
    open val showsIdle: Boolean get() = false

    /** How many squares the game's street map has in a row, and so has the picture with the icons of its radar. */
    open val mapColumns: Int get() = 1

    /** Changes a texture's colours as it arrives, for instance a font that keeps its shape in one colour. */
    open fun recolour(name: String, pixels: IntArray) {}

    /**
     * Makes the pictures [draw] uses out of the [textures] found so far. This and [recolour] run on the loading thread
     * and must not touch what [draw] and [sample] keep.
     */
    open fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = textures

    /**
     * The parts of the game's pictures that every scene has its own of, as [GamePanelNative.load] takes them. When the scene
     * changes they are loaded again, and only the textures that [stays] knows are kept.
     */
    open val ofScene: Int get() = -1

    /** Whether two scenes lie side by side, so that the map of one still shows where the player is just after the border. */
    open fun beside(scene: Int, other: Int): Boolean = false

    /** The values of a reading that go with the map of its scene, and mean something else with that of another. */
    open val ofMap: List<Field> get() = listOf(Field.Scene)

    /** Whether a texture is the same in every scene, and one that [draw] uses as it is. */
    open fun stays(name: String): Boolean = false

    /**
     * The parts of the game's pictures that the game goes on painting, such as a map it uncovers as the player walks, as
     * [GamePanelNative.load] takes them. They are loaded again when [painted] gives another number.
     */
    open val changing: Int get() = 0

    /** Stands for what the game has in the pictures of [changing] now, or 0 while it has nothing there. */
    open fun painted(v: GamePanelFrame): Int = 0

    /** The names of the pictures that [draw] can only use now, because the game loads them when it first needs them itself. */
    open fun needed(v: GamePanelFrame): List<String> = emptyList()

    /** Takes note of a new reading. Returns true when that changes the drawing beyond the reading's own values. */
    open fun sample(v: GamePanelFrame, now: Long): Boolean = false

    /** Forgets earlier readings: another scene was loaded, or there has been nothing to read for a while. */
    open fun reset() {}

    /** The game's letters, which [Pen.label] writes with. Without them it has Android's. */
    open val gameFont: GameFont? get() = null

    /** The colours of the panel's bar while these gauges are up. */
    abstract val bar: BarColours

    /**
     * Covers the visible area, before [draw] and without any reading. The bar above the page shows the part of it that
     * would come next there, so it goes by the visible area and by places in the drawing, not by its edges.
     */
    abstract fun Pen.ground()

    /** What the game need not draw on its own screen while these gauges are on theirs, with the [pictures] there are. */
    open fun draws(pictures: Pictures): Set<Item> = emptySet()

    /** Draws the page, and says with [Pen.onTap] what in it can be tapped. */
    abstract fun Pen.draw(v: GamePanelFrame)
}

/** What stands on [GameGauges.ground] in the panel's bar. */
internal class BarColours(
    /** The page switch's fill, and the ground's own colour where it is closest to the text's. */
    val ground: Int,
    val text: Int,
    /** The page switch's outline and text. */
    val accent: Int,
)

/** The last half minute of one value. */
internal class History {
    val values = IntArray(120)
    var size = 0
        private set
    private var last = 0L

    /** Returns whether the value was due, which is every quarter of a second. */
    fun add(value: Int, now: Long): Boolean {
        if (now - last < 250) return false
        if (size == values.size) values.copyInto(values, 0, 1) else size++
        values[size - 1] = value
        last = now
        return true
    }

    fun clear() {
        size = 0
    }
}

/** The part of a picture that has something in it, in its pixels. */
private fun filled(image: Bitmap): Rect? {
    val w = image.width
    val pixels = IntArray(w * image.height)
    image.getPixels(pixels, 0, w, 0, 0, w, image.height)
    val inked = pixels.indices.filter { pixels[it] ushr 24 >= 128 }
    if (inked.isEmpty()) return null
    return Rect(inked.minOf { it % w }, inked.first() / w, inked.maxOf { it % w } + 1, inked.last() / w + 1)
}

/** A game's pictures by name, and the paint they are drawn with. */
internal class Pictures(
    private val images: Map<String, Bitmap>,
    /** The part of the outline of a race track that has something in it. */
    val track: Rect? = images["outline"]?.let(::filled),
    val hasStreets: Boolean = "map" in images,
    /** What [numbers] gives without a picture, for tests, where Android has no pictures. */
    known: Map<String, FloatArray> = emptyMap(),
) {
    private val paint = Paint(Paint.FILTER_BITMAP_FLAG)
    private val tints = SparseArray<PorterDuffColorFilter>()
    private val source = Rect()
    private val target = RectF()
    private val matrix = Matrix()
    private val map = images["map"]
    private val streets = map?.let { BitmapShader(it, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP) }
    private val spacings = HashMap<Sheet, Spacing>()
    private val letters = HashMap<GameFont, Letters>()
    private val icons = HashMap<Int, Boolean>()
    private val numbers = HashMap<String, FloatArray?>(known)

    /**
     * The numbers in a picture that stands for some: two pixels for each, with half of its bits in the lower half of a
     * pixel, the upper half first. Null when the picture is not there.
     */
    fun numbers(name: String): FloatArray? = numbers.getOrPut(name) {
        images[name]?.let { image ->
            val pixels = IntArray(image.width * image.height)
            image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
            FloatArray(pixels.size / 2) { Float.fromBits(pixels[2 * it] shl 16 or (pixels[2 * it + 1] and 0xffff)) }
        }
    }

    operator fun contains(name: String): Boolean = name in images || numbers[name] != null

    /** Where the letters of a [font] are, or null while its picture or its table is not there. */
    fun letters(font: GameFont): Letters? {
        letters[font]?.let { return it }
        if (font.name !in this) return null
        val made = when (val places = font.places) {
            is GameFont.Rows -> Letters.of(font, places)
            is GameFont.Table -> Letters.of(font, numbers(places.name) ?: return null)
            is GameFont.Grid -> {
                // An outline is wider than the letter in it.
                val image = images[font.under?.name ?: font.name] ?: return null
                val pixels = IntArray(image.width * image.height)
                image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
                Letters.of(font, places, pixels, image.width)
            }
        }
        letters[font] = made
        return made
    }

    private fun spacing(sheet: Sheet, image: Bitmap): Spacing = spacings.getOrPut(sheet) {
        val pixels = IntArray(if (sheet.shaped) image.width * image.height else 0)
        if (sheet.shaped) image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
        Spacing(sheet, pixels, image.width)
    }

    private fun tint(color: Int) {
        paint.colorFilter = if (color == 0) null else tints[color]
            ?: PorterDuffColorFilter(color, PorterDuff.Mode.SRC_IN).also { tints.put(color, it) }
    }

    /** Draws a whole picture, in one [color] or in its own with 0. False when the picture is not there. */
    fun draw(canvas: Canvas, name: String, x: Float, y: Float, w: Float, h: Float, color: Int = 0): Boolean {
        val image = images[name] ?: return false
        target.set(x, y, x + w, y + h)
        tint(color)
        canvas.drawBitmap(image, null, target, paint)
        return true
    }

    /** Draws one icon of the game's radar, by its number, from a picture with [columns] in a row. False when there is none. */
    fun icon(canvas: Canvas, number: Int, columns: Int, x: Float, y: Float, size: Float): Boolean {
        val image = images["marks"] ?: return false
        val side = image.width / columns
        val left = number % columns * side
        val top = number / columns * side
        val there = icons.getOrPut(number) {
            val pixels = IntArray(side * side)
            if (top + side <= image.height) image.getPixels(pixels, 0, side, left, top, side, side)
            pixels.any { it ushr 24 >= 128 }
        }
        if (!there) return false
        source.set(left, top, left + side, top + side)
        target.set(x, y, x + size, y + size)
        tint(0)
        canvas.drawBitmap(image, source, target, paint)
        return true
    }

    /** Draws one cell of a picture made of cells with [columns] in a row. False when the picture is not there. */
    fun cell(
        canvas: Canvas, name: String, number: Int, columns: Int, width: Int, height: Int, x: Float, y: Float, w: Float, h: Float,
    ): Boolean {
        val image = images[name] ?: return false
        source.set(number % columns * width, number / columns * height, (number % columns + 1) * width, (number / columns + 1) * height)
        target.set(x, y, x + w, y + h)
        tint(0)
        canvas.drawBitmap(image, source, target, paint)
        return true
    }

    /** Draws the part of a picture from [left], [top] to [right], [bottom] in its own pixels. False when the picture is not there. */
    fun part(
        canvas: Canvas, name: String, left: Int, top: Int, right: Int, bottom: Int, x: Float, y: Float, w: Float, h: Float, color: Int = 0,
    ): Boolean {
        val image = images[name] ?: return false
        source.set(left, top, right, bottom)
        target.set(x, y, x + w, y + h)
        tint(color)
        canvas.drawBitmap(image, source, target, paint)
        return true
    }

    /** How wide a whole picture is in its own pixels, or null when it is not there. */
    fun widthOf(name: String): Int? = images[name]?.width

    /** How high it is. */
    fun heightOf(name: String): Int? = images[name]?.height

    /** How wide [text] is in the [sheet]'s own pixels, or 0 without the sheet. */
    fun width(sheet: Sheet, text: String): Int = images[sheet.name]?.let { spacing(sheet, it).width(text) } ?: 0

    /** Draws a whole picture as large as it fits into a box, in the middle of it. */
    fun fitted(canvas: Canvas, name: String, x: Float, y: Float, w: Float, h: Float): Boolean {
        val image = images[name] ?: return false
        return around(canvas, name, x + w / 2, y + h / 2, minOf(w / image.width, h / image.height))
    }

    /** Draws a whole picture around a point, each of its pixels [k] units large. */
    fun around(canvas: Canvas, name: String, x: Float, y: Float, k: Float): Boolean {
        val image = images[name] ?: return false
        return draw(canvas, name, x - image.width * k / 2, y - image.height * k / 2, image.width * k, image.height * k)
    }

    /**
     * Writes [text] from a [sheet], whose cells become [cell] by [height]. False, with nothing drawn, when the sheet is
     * missing or lacks a character.
     */
    fun text(canvas: Canvas, sheet: Sheet, text: String, x: Float, y: Float, cell: Float, height: Float, color: Int): Boolean {
        val image = images[sheet.name] ?: return false
        if (text.any { it != ' ' && sheet.characters.indexOf(it) < 0 }) return false
        tint(color)
        val spacing = spacing(sheet, image)
        val scale = cell / sheet.width
        var at = 0
        for (ch in text) {
            val index = sheet.characters.indexOf(ch)
            if (index >= 0 && spacing.until[index] > spacing.from[index]) {
                val left = index % sheet.columns * sheet.width
                val top = index / sheet.columns * sheet.rowHeight + sheet.top
                val from = spacing.from[index]
                val until = spacing.until[index]
                source.set(left + from, top, left + until, top + sheet.height)
                target.set(x + at * scale, y, x + (at + until - from) * scale, y + height)
                canvas.drawBitmap(image, source, target, paint)
            }
            at += spacing.advance(index)
        }
        return true
    }

    /**
     * Fills a circle with the map around a position in decimetres. [k] is the drawing's units to a decimetre, and [pixel]
     * the decimetres to one of the map's pixels: 128 of them are 500 metres in a Grand Theft Auto game.
     */
    fun streets(
        canvas: Canvas, x: Float, y: Float, radius: Float, east: Int, north: Int, k: Float, pixel: Float = 5000f / 128,
    ): Boolean {
        val tile = map ?: return false
        val shader = streets ?: return false
        // North is up, and the world's origin is in the middle.
        val scale = k * pixel
        matrix.setScale(scale, scale)
        matrix.postTranslate(x - east * k - tile.width * scale / 2, y + north * k - tile.height * scale / 2)
        shader.setLocalMatrix(matrix)
        tint(0)
        paint.shader = shader
        canvas.drawCircle(x, y, radius, paint)
        paint.shader = null
        return true
    }
}

/**
 * How the places of a map come to those on the page while it is turned like the game's own: [east], [north] is drawn at [x], [y], one
 * of the map's units is [k] of the drawing's, and [turn] is how far the map is turned clockwise, in degrees.
 */
internal class MapView(val x: Float, val y: Float, val east: Float, val north: Float, val k: Float, val turn: Float) {
    val sine = sin(Math.toRadians(turn.toDouble())).toFloat()
    val cosine = cos(Math.toRadians(turn.toDouble())).toFloat()

    /** How far a place is to the right of [x], and how far below [y]. */
    fun right(e: Float, n: Float) = ((e - east) * cosine + (n - north) * sine) * k
    fun below(e: Float, n: Float) = ((e - east) * sine - (n - north) * cosine) * k

    fun across(e: Float, n: Float) = x + right(e, n)
    fun down(e: Float, n: Float) = y + below(e, n)

    fun right(e: Int, n: Int) = right(e.toFloat(), n.toFloat())
    fun below(e: Int, n: Int) = below(e.toFloat(), n.toFloat())
    fun across(e: Int, n: Int) = x + right(e, n)
    fun down(e: Int, n: Int) = y + below(e, n)

    /** The same map turned further. For the sign for the north, where that is not at the top of the map's picture. */
    fun further(degrees: Float) = MapView(x, y, east, north, k, turn + degrees)
}

/** How far a game turns its small map now, in degrees clockwise. While it does not say, the map stays as it was. */
internal class MapTurn {
    var degrees = 0f
        private set

    fun sample(v: GamePanelFrame) {
        if (v[Field.Turned] != KEEPS) degrees = v[Field.Turned] / 10f
    }

    companion object {
        /** What a reader says for that: KEEPS_TURN in pcsx2/GamePanels/GamePanels.h. */
        const val KEEPS = 3600
    }
}

/**
 * A picture of characters in rows: their order, the size of their cells, and where the first row starts. A [shaped] one
 * sets each character by the width of its own shape, [gap] apart, and the others cell by cell. All in pixels. The digits of a
 * shaped one share a width, except in one that is [loose].
 */
internal class Sheet(
    val name: String, val characters: String, val columns: Int, val width: Int, val height: Int,
    val rowHeight: Int = height, val top: Int = 0, val shaped: Boolean = false, val gap: Int = 0, val space: Int = width,
    val loose: Boolean = false,
)

/**
 * The columns of its cell each character of a [sheet] is drawn from, and so how much room it takes. The digits mostly share
 * theirs, so that a number stays in place while it changes.
 */
internal class Spacing(private val sheet: Sheet, pixels: IntArray, imageWidth: Int) {
    val from = IntArray(sheet.characters.length)
    val until = IntArray(sheet.characters.length) { sheet.width }

    init {
        if (sheet.shaped) {
            for (i in from.indices) {
                val left = i % sheet.columns * sheet.width
                val top = i / sheet.columns * sheet.rowHeight + sheet.top
                val inked = (0 until sheet.width).filter { x ->
                    (top until top + sheet.height).any { y -> pixels[y * imageWidth + left + x] ushr 24 != 0 }
                }
                from[i] = inked.firstOrNull() ?: 0
                until[i] = (inked.lastOrNull() ?: -1) + 1
            }
            val digits = from.indices.filter { sheet.characters[it].isDigit() && until[it] > 0 }
            if (digits.isNotEmpty() && !sheet.loose) {
                val first = digits.minOf { from[it] }
                val last = digits.maxOf { until[it] }
                for (i in digits) {
                    from[i] = first
                    until[i] = last
                }
            }
        }
    }

    /** From the start of a character to the start of the next. One without a shape is a space. */
    fun advance(index: Int): Int =
        if (index < 0 || until[index] == 0) sheet.space else until[index] - from[index] + sheet.gap

    fun width(text: String): Int = text.sumOf { advance(sheet.characters.indexOf(it)) } - sheet.gap
}

/** The shapes and lettering the gauges are drawn with, in the drawing's units. Open for tests, which look at what is drawn. */
internal open class Pen {
    lateinit var canvas: Canvas
    lateinit var pictures: Pictures

    /** The visible area, which is not the drawing's: a ground covers all of it. */
    var left = 0f
    var top = 0f
    var right = 0f
    var bottom = 0f

    /** Whether pictures from the disc are missing and may still come. */
    var discToCome = false

    // ---- The height ----

    /** How many times as high the page is as the 800 units it is laid out for, from 1 to [TALLEST]. A higher view has it in the middle. */
    val tall: Float get() = ((bottom - top) / GamePanelFit.HEIGHT).coerceIn(1f, TALLEST)

    /** Where a place that is [y] in 800 units comes in the height there is: 0 is the upper edge, 800 the lower one. Not for the ground. */
    fun at(y: Float): Float = GamePanelFit.HEIGHT / 2 + (y - GamePanelFit.HEIGHT / 2) * tall

    /** A size between [least] in 800 units and [most] in the highest page, for what cannot be [tall] times as large. */
    fun grow(least: Float, most: Float): Float = least + (most - least) * (tall - 1) / (TALLEST - 1)

    /**
     * Whether a page with two arrangements uses the one for a high page. Some pages, above all those with a round map, cannot
     * take more height by growing: what stands beside the map has to go below it.
     */
    val high: Boolean get() = bottom > (GamePanelFit.HEIGHT + HIGH) / 2

    /**
     * A number of a page with two arrangements: [usual] in the one that is laid out for 800 units and in the middle of up to
     * [HIGH], or [inHigh] in the other, which is laid out for an Ayn Thor's page, from -124 to 924.
     */
    fun pick(usual: Float, inHigh: Float): Float = if (high) inHigh else usual

    /** Draws something [k] times as large, with its place [x], [y] at [toX], [toY]. For a gauge that is drawn in places of its own. */
    open fun enlarged(k: Float, x: Float, y: Float, toX: Float = x, toY: Float = y, draw: () -> Unit) {
        canvas.save()
        canvas.translate(toX - x, toY - y)
        canvas.scale(k, k, x, y)
        draw()
        canvas.restore()
    }

    /** Draws something turned around a place, by so many [degrees] clockwise. */
    open fun rotated(degrees: Float, x: Float, y: Float, draw: () -> Unit) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        draw()
        canvas.restore()
    }

    /**
     * The streets of [Pictures.streets] in a circle around the middle of a map, turned with it. Until they are [there] a plain grid is
     * in their place.
     */
    fun streets(view: MapView, radius: Float, pixel: Float, there: Boolean = true) = rotated(view.turn, view.x, view.y) {
        with(view) {
            if (there && pictures.streets(canvas, x, y, radius, east.toInt(), north.toInt(), k, pixel)) return@with
            path.rewind()
            path.addCircle(x, y, radius, Path.Direction.CW)
            canvas.clipPath(path)
            for (i in -5..5) {
                val column = x + i * 70 - (east * k) % 70
                val row = y + i * 70 + (north * k) % 70
                line(column, y - 420, column, y + 420, RULE)
                line(x - 420, row, x + 420, row, RULE)
            }
        }
    }

    /** The letter for north, upright on a disc that goes around the middle of a map as it turns, [far] from it. */
    fun north(view: MapView, far: Float, radius: Float, size: Float = 40f, ground: Int = BLACK, ink: Int = INK) {
        val x = view.x + far * view.sine
        val y = view.y - far * view.cosine
        disc(x, y, radius, ground)
        label("N", x, y + size * .35f, size, ink, CENTER, bold = true)
    }

    /**
     * The same for a map that fills a box, [w] wide and [h] high: at the edge of the box, in its direction. Where words lie on the map, it is
     * so much further in: [above] at the top and [below] at the bottom.
     */
    fun northAtEdge(view: MapView, w: Float, h: Float, above: Float = 0f, below: Float = 0f) {
        val sideways = (w / 2 - 34f) / abs(view.sine).coerceAtLeast(.001f)
        val upright = (h / 2 - 34f - if (view.cosine < 0f) below else above) / abs(view.cosine).coerceAtLeast(.001f)
        north(view, min(sideways, upright), 26f, 32f)
    }

    // ---- Taps ----

    /** A part of the page that a finger can use, at least 100 units wide and high. */
    class Place(val left: Float, val top: Float, val right: Float, val bottom: Float, val holds: Boolean, val act: (held: Boolean) -> Unit)

    /** What was drawn last with [onTap]. */
    val places = ArrayList<Place>()

    /**
     * Lets a part of the page do something after a tap or a hold. A page says it in its drawing, so that a finger always finds
     * what is there. Without [holds] a hold does nothing. Not within [enlarged].
     */
    fun onTap(x: Float, y: Float, w: Float, h: Float, holds: Boolean = true, act: (held: Boolean) -> Unit) {
        places += Place(x, y, x + w, y + h, holds, act)
    }

    /** A tap at a place in the drawing, or a hold. Returns whether something is there. */
    fun tap(x: Float, y: Float, held: Boolean): Boolean {
        val place = places.lastOrNull { x >= it.left && x < it.right && y >= it.top && y < it.bottom } ?: return false
        if (held && !place.holds) return false
        place.act(held)
        return true
    }

    // ---- Shapes and lettering ----

    val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    val path = Path()
    private val heavy = Typeface.create("sans-serif", Typeface.BOLD)
    private val medium = Typeface.create("sans-serif-medium", Typeface.NORMAL)

    fun fill(color: Int) {
        paint.style = Paint.Style.FILL
        paint.color = color
        paint.strokeCap = Paint.Cap.ROUND
    }

    fun stroke(color: Int, width: Float) {
        fill(color)
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = width
    }

    /** The font of the page that is drawn: [GameGauges.gameFont]. */
    var gameFont: GameFont? = null

    /**
     * Text on the baseline [y], in the game's letters. [size] is that of Android's font with capitals of the same height. Android's font takes
     * over for the whole text while the game's letters are not there, or when they lack one of its characters: with the [face], or [bold], as it is
     * on a page with letters of its game. A text that would be wider than [width] gets narrower in the game's letters before it gets smaller.
     * Returns how wide it is.
     */
    open fun label(
        s: String, x: Float, y: Float, size: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, bold: Boolean = gameFont != null,
        width: Float = Float.MAX_VALUE, font: GameFont? = gameFont, face: Typeface? = if (bold) heavy else medium,
    ): Float {
        val text = written(s, font)
        val signed = font?.signed(text) ?: text
        val letters = lettersFor(signed, font)
        if (font != null && letters != null) {
            val k = size * GameFont.ANDROID / font.capital
            val natural = letters.width(signed) * k * font.stretch
            val fit = if (natural > width) width / natural else 1f
            val across = k * font.stretch * fit
            val up = k * min(1f, fit / font.narrowest)
            val left = when (align) {
                Paint.Align.LEFT -> x
                Paint.Align.CENTER -> x - natural * fit / 2
                Paint.Align.RIGHT -> x - natural * fit
            }
            val top = y - font.base * up
            font.under?.let { write(signed, font, letters, it.name, left + it.x * across, top + it.y * up, across, up, it.color) }
            write(signed, font, letters, font.name, left, top, across, up, if (font.coloured) 0 else color)
            return natural * fit
        }
        fill(color)
        paint.typeface = face
        paint.textAlign = align
        paint.textSize = max(size, font?.least ?: 0f)
        val natural = paint.measureText(text)
        if (natural > width) paint.textSize *= width / natural
        canvas.drawText(text, x, y, paint)
        return min(natural, width)
    }

    /** How wide [label] makes a text that has all the room it needs. */
    fun labelWidth(s: String, size: Float, bold: Boolean = gameFont != null, font: GameFont? = gameFont): Float {
        val text = written(s, font)
        val signed = font?.signed(text) ?: text
        val letters = lettersFor(signed, font)
        if (font != null && letters != null) return letters.width(signed) * size * GameFont.ANDROID / font.capital * font.stretch
        paint.typeface = if (bold) heavy else medium
        paint.textSize = max(size, font?.least ?: 0f)
        return paint.measureText(text)
    }

    /** A text in lines for [label] that are not wider than [width]. A word is never cut, and what is beyond [most] lines stays in the last one. */
    fun labelLines(
        s: String, size: Float, width: Float, most: Int = Int.MAX_VALUE, bold: Boolean = gameFont != null, font: GameFont? = gameFont,
    ): List<String> = wrapped(s, width, most) { labelWidth(it, size, bold, font) }

    private fun written(s: String, font: GameFont?) = if (font?.capitals == true) s.uppercase(Locale.ROOT) else s

    private fun lettersFor(text: String, font: GameFont?): Letters? = if (font == null) null else pictures.letters(font)?.takeIf { it.has(text) }

    private fun write(text: String, font: GameFont, letters: Letters, picture: String, x: Float, y: Float, across: Float, up: Float, color: Int) {
        var at = x
        for (ch in text) {
            val i = letters.find(ch)
            val wide = letters.width[i]
            val high = letters.height[i]
            if (wide > 0 && high > 0) {
                val left = letters.left[i]
                val top = letters.top[i]
                val k = font.scale
                letter(
                    picture, left * k, top * k, (left + wide) * k, (top + high) * k,
                    at + letters.right[i] * across, y + letters.down[i] * up, wide * across, high * up, color,
                )
            }
            at += letters.room[i] * across
        }
    }

    /** Draws one letter, which is this part of a picture. */
    protected open fun letter(name: String, left: Int, top: Int, right: Int, bottom: Int, x: Float, y: Float, w: Float, h: Float, color: Int) {
        pictures.part(canvas, name, left, top, right, bottom, x, y, w, h, color)
    }

    open fun box(x: Float, y: Float, w: Float, h: Float, color: Int = SLATE, corner: Float = 24f) {
        fill(color)
        canvas.drawRoundRect(x, y, x + w, y + h, corner, corner, paint)
    }

    open fun line(x: Float, y: Float, x2: Float, y2: Float, color: Int, width: Float = 2f) {
        fill(color)
        paint.strokeWidth = width
        canvas.drawLine(x, y, x2, y2, paint)
    }

    open fun disc(x: Float, y: Float, radius: Float, color: Int) {
        fill(color)
        canvas.drawCircle(x, y, radius, paint)
    }

    open fun picture(name: String, x: Float, y: Float, w: Float, h: Float, color: Int = 0): Boolean =
        pictures.draw(canvas, name, x, y, w, h, color)

    /** A curve of the last half minute, from 0 to [full], with its newest end at the right edge. */
    fun graph(history: History, x: Float, y: Float, w: Float, h: Float, full: Int, color: Int) {
        for (i in 0..4) line(x, y + h * i / 4, x + w, y + h * i / 4, 0x42b8c9dd)
        curve(history, x, y, w, h, 0, full, color)
    }

    fun curve(history: History, x: Float, y: Float, w: Float, h: Float, low: Int, high: Int, color: Int) {
        if (history.size == 0) return
        path.rewind()
        var py = y
        for (i in 0 until history.size) {
            val px = x + w - w * (history.size - 1 - i) / (history.values.size - 1)
            py = y + h - h * (history.values[i].coerceIn(low, high) - low) / (high - low)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, 5f)
        canvas.drawPath(path, paint)
        disc(x + w, py, 8f, color)
    }

    companion object {
        /** An Ayn Thor's lower screen has 1049 units below the bar, the highest of the screens the pages are made for. */
        const val TALLEST = 1050f / GamePanelFit.HEIGHT

        /** From this height on a page with two arrangements uses the one for a high page. */
        const val HIGH = 1000f

        val RIGHT = Paint.Align.RIGHT
        val CENTER = Paint.Align.CENTER
        const val INK = 0xfff4f6f9.toInt()
        const val DIM = 0xffa5b3c5.toInt()
        const val SLATE = 0xff162230.toInt()
        const val RULE = 0xff304154.toInt()
        const val ORANGE = 0xffff9d69.toInt()
        const val BLACK = 0xff060508.toInt()
        const val GOLD = 0xffedcb88.toInt()
    }
}
