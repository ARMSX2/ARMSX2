package com.armsx2.ui.ps2

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Typeface
import android.util.Log
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import kotlin.math.roundToInt

/**
 * A symbol from the OSD's own sheet (FNTEXOSD) that a line of text can hold, as the BIOS writes them
 * into its strings: its ink's span across a cell (or two), on [row]; set like a letter.
 */
class Ps2Symbol(val u0: Float, val u1: Float, val row: Int) {
    val width: Float get() = u1 - u0 + 1f
}

/**
 * The BIOS font for PS2 Mode's Compose screens: FNTASCII as an image with its glyph boxes
 * ([Ps2Glyphs]), so text measures and looks as in the GL scenes; the symbols the BIOS sets in its
 * text ([symbol]: ® and the Memory Card's PS2 mark) from FNTEXOSD ([symbols]). A character neither
 * has (any language's letters beyond ASCII) is drawn in the system's sans face the same way: a
 * light fill inside a dark outline, sized to the sheet's letters.
 */
class Ps2ComposeFont(
    val image: ImageBitmap,
    val glyphs: Ps2Glyphs,
    val symbols: ImageBitmap? = null,
    private val symbolBoxes: Map<Char, Ps2Symbol> = emptyMap(),
) {
    /** The face for what the sheet lacks, at 1 frame pixel per unit; drawn scaled. */
    private val other = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create("sans-serif", Typeface.BOLD)
        textSize = OTHER_SIZE
    }

    /** [ch] as one of the OSD sheet's symbols, if it is one and the sheet was read. */
    fun symbol(ch: Char): Ps2Symbol? = if (symbols != null) symbolBoxes[ch] else null

    fun otherWidth(ch: Char): Float = symbol(ch)?.let { it.width - 3f } ?: otherWidths.getOrPut(ch) { other.measureText(ch.toString()) + 3f }

    /** The face's widths, measured once a letter (a CJK or Cyrillic line measures every letter on every wrap). */
    private val otherWidths = HashMap<Char, Float>()

    /** Width of [text] in frame pixels at [scale]. */
    fun width(text: String, scale: Float = 1f): Float =
        if (readsRtl(text)) lineWidth(text) * scale else glyphs.width(text, scale) { otherWidth(it) }

    /**
     * A line in a right-to-left script ([readsRtl]) measured whole in the system face, as [ps2Text]
     * draws it: joined letters run narrower than the same letters set one by one. Kept per line, as
     * the lists measure the same few lines every frame and wrapping measures each line's growing start.
     */
    private fun lineWidth(text: String): Float = lineWidths.getOrPut(text) { other.measureText(rtlLine(text)) + 3f }

    private val lineWidths = object : LinkedHashMap<String, Float>(64, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Float>?): Boolean = size > 512
    }

    /**
     * The face's outline and fill, made once and set for each letter as it is drawn (always on the
     * main thread): a line in another script made two of them for every letter on every frame.
     */
    internal val otherStroke = Paint(other).apply { style = Paint.Style.STROKE; strokeJoin = Paint.Join.ROUND }
    internal val otherFill = Paint(other).apply { style = Paint.Style.FILL }
    internal val oneLetter = CharArray(1)

    /**
     * Where the digits' ink runs down a 40-row cell (its first row, and the row after its last), read
     * from the sheet once: marks drawn beside text (the battery, L1 and R1) are centred on it.
     */
    val digitRows: Pair<Float, Float> by lazy {
        runCatching {
            val w = image.width; val h = image.height
            val px = IntArray(w * h)
            image.readPixels(px)
            var top = 40; var bottom = -1
            for (ch in '0'..'9') {
                val i = glyphs.index(ch)
                if (i < 0) continue
                val cx = (i % 8) * 32; val cy = (i / 8) * 40
                for (yy in 0 until 40) for (xx in 0 until 32) {
                    if (cy + yy >= h || cx + xx >= w) continue
                    if (((px[(cy + yy) * w + cx + xx] ushr 24) and 0xFF) > 64) {
                        if (yy < top) top = yy
                        if (yy > bottom) bottom = yy
                    }
                }
            }
            if (bottom < top) DIGIT_TOP to DIGIT_BOTTOM else top.toFloat() to (bottom + 1).toFloat()
        }.getOrDefault(DIGIT_TOP to DIGIT_BOTTOM)
    }

    companion object {
        /** The BIOS's Memory Card mark, a small "(PS2)", written where its strings put \x07o016. */
        const val PS2_MARK = '\uE010'

        /**
         * The symbols' boxes on FNTEXOSD (512 wide, 32 x 40 cells, sixteen a row), measured as
         * [Ps2Glyphs] measures letters: ® in cell 4, the Memory Card mark across cells 16 and 17.
         */
        fun symbolBoxes(sheet: Ps2Texture): Map<Char, Ps2Symbol> {
            fun box(x0: Int, cells: Int, row: Int): Ps2Symbol? {
                var min = Int.MAX_VALUE; var max = -1
                for (y in 0 until 40) for (x in 0 until 32 * cells) {
                    val sx = x0 + x; val sy = row * 40 + y
                    if (sx >= sheet.width || sy >= sheet.height) continue
                    if ((sheet.rgba[(sy * sheet.width + sx) * 4 + 3].toInt() and 0xFF) > 0) {
                        if (x < min) min = x
                        if (x > max) max = x
                    }
                }
                return if (max < 0) null else Ps2Symbol(x0 + min - 0.5f, x0 + max + 1.5f, row)
            }
            return buildMap {
                box(4 * 32, 1, 0)?.let { put('\u00AE', it) }
                box(0, 2, 1)?.let { put(PS2_MARK, it) }
            }
        }

        /** Where digits sit in a cell when the sheet cannot be read: about its baseline ([OTHER_BASELINE]). */
        private const val DIGIT_TOP = 9f
        private const val DIGIT_BOTTOM = 30f
        /** The system face's size for a 40-pixel cell, and where its baseline sits in the cell. */
        const val OTHER_SIZE = 26f
        const val OTHER_BASELINE = 29f
    }
}

/**
 * Whether [text] holds letters of a right-to-left script (Arabic, Persian). Such a line goes to the
 * system face whole ([ps2Text]): set letter by letter, as other scripts beyond ASCII are, it came out
 * unjoined and in the order it is stored, which reads backwards.
 */
internal fun readsRtl(text: String): Boolean = text.any {
    val d = Character.getDirectionality(it)
    d == Character.DIRECTIONALITY_RIGHT_TO_LEFT || d == Character.DIRECTIONALITY_RIGHT_TO_LEFT_ARABIC
}

/** [text] as the system face draws it: the BIOS's Memory Card mark, a symbol of its own sheet, spelled out. */
internal fun rtlLine(text: String): String = text.replace(Ps2ComposeFont.PS2_MARK.toString(), "(PS2)")

/** What PS2 Mode's Compose screens need from the BIOS, read once when PS2 Mode starts. */
object Ps2Assets {
    val font = mutableStateOf<Ps2ComposeFont?>(null)
    /** TEXCMARU: the face buttons' marks in 32x32 quarters, Square and Triangle above Cross and Circle. */
    val buttons = mutableStateOf<ImageBitmap?>(null)
    /** FNTEXOSD: the OSD's symbols (the list's up/down marker among them). */
    val symbols = mutableStateOf<ImageBitmap?>(null)
    /** TEXBNAV2 and TEXBNAV1: the Browser's orb, its glow and its white heart. */
    val orbGlow = mutableStateOf<ImageBitmap?>(null)
    val orbHeart = mutableStateOf<ImageBitmap?>(null)
    /** TEXBCDPB: the CD Player's buttons (play, stop, previous, pause, next, back, forward). */
    val cdButtons = mutableStateOf<ImageBitmap?>(null)

    private fun image(t: Ps2Texture): ImageBitmap {
        val px = IntArray(t.width * t.height)
        for (i in px.indices) {
            val r = t.rgba[i * 4].toInt() and 0xFF
            val g = t.rgba[i * 4 + 1].toInt() and 0xFF
            val b = t.rgba[i * 4 + 2].toInt() and 0xFF
            val a = t.rgba[i * 4 + 3].toInt() and 0xFF
            px[i] = (a shl 24) or (r shl 16) or (g shl 8) or b
        }
        return Bitmap.createBitmap(px, t.width, t.height, Bitmap.Config.ARGB_8888).asImageBitmap()
    }

    @Volatile private var loading = false

    fun load(context: Context) {
        if (font.value != null || loading) return
        loading = true
        Thread({
            runCatching {
                val file = activeBiosFile(context) ?: return@runCatching
                val bios = Ps2Bios.open(file) ?: return@runCatching
                val sheet = bios.asciiFont() ?: return@runCatching
                val symSheet = bios.osdSymbols()
                val syms = symSheet?.let { image(it) }
                val made = Ps2ComposeFont(image(sheet), Ps2Glyphs(sheet), syms, symSheet?.let { Ps2ComposeFont.symbolBoxes(it) }.orEmpty())
                val marks = bios.texture("TEXCMARU")?.let { image(it) }
                val glow = bios.texture("TEXBNAV2")?.let { image(it) }
                val heart = bios.texture("TEXBNAV1")?.let { image(it) }
                val cd = bios.texture("TEXBCDPB")?.let { image(it) }
                android.os.Handler(android.os.Looper.getMainLooper()).post {
                    buttons.value = marks; symbols.value = syms; orbGlow.value = glow; orbHeart.value = heart; cdButtons.value = cd; font.value = made
                }
            }.onFailure { Log.w(Ps2View.TAG, "PS2 Mode font", it) }
            // No letters, no PS2 Mode: every screen of it writes in them.
            if (font.value == null) android.os.Handler(android.os.Looper.getMainLooper()).post {
                if (font.value == null && Ps2Mode.active.value) Ps2Mode.unreadable(context)
            }
            loading = false
        }, "ps2-assets").start()
    }
}

/**
 * Draws [text] with its top left at ([x], [y]) in frame pixels. [unit] is screen pixels per frame
 * pixel; [color] tints the letters' fill (the outline stays dark), as the console's vertex colour
 * does.
 */
fun DrawScope.ps2Text(
    font: Ps2ComposeFont,
    text: String,
    x: Float,
    y: Float,
    unit: Float,
    color: Color,
    scale: Float = 1f,
    alpha: Float = 1f,
) {
    if (alpha <= 0f) return
    if (readsRtl(text)) {
        // The whole line in the system face, through Android's text layout: its letters joined and
        // the line laid out right to left (digits and Latin words in it as they read), in the same
        // light fill inside a dark outline as the face's single letters below.
        val size = Ps2ComposeFont.OTHER_SIZE * scale * unit
        val bx = (x + 1.5f * scale) * unit
        val by = (y + Ps2ComposeFont.OTHER_BASELINE * scale) * unit
        val line = rtlLine(text)
        drawIntoCanvas { canvas ->
            val stroke = font.otherStroke.apply {
                textSize = size
                strokeWidth = 3f * scale * unit
                this.color = Color.Black.copy(alpha = alpha).toArgb()
            }
            val fill = font.otherFill.apply {
                textSize = size
                this.color = color.copy(alpha = alpha * color.alpha).toArgb()
            }
            canvas.nativeCanvas.drawText(line, bx, by, stroke)
            canvas.nativeCanvas.drawText(line, bx, by, fill)
        }
        return
    }
    val tint = ColorFilter.tint(color, BlendMode.Modulate)
    var px = x
    for (ch in text) {
        val i = font.glyphs.index(ch)
        if (i >= 0) {
            val w = font.glyphs.width(i)
            val sx = font.glyphs.u0[i].roundToInt()
            val sw = (font.glyphs.u1[i] - font.glyphs.u0[i]).roundToInt().coerceAtLeast(1)
            val cy = (i / 8) * 40
            drawImage(
                font.image,
                srcOffset = IntOffset(sx, cy),
                srcSize = IntSize(sw, 40),
                dstOffset = IntOffset((px * unit).roundToInt(), (y * unit).roundToInt()),
                dstSize = IntSize((w * scale * unit).roundToInt().coerceAtLeast(1), (40f * scale * unit).roundToInt().coerceAtLeast(1)),
                alpha = alpha,
                colorFilter = tint,
            )
            px += (w - 3f) * scale
        } else if (font.symbol(ch) != null) {
            val sym = font.symbol(ch)!!
            val sheet = font.symbols!!
            drawImage(
                sheet,
                srcOffset = IntOffset(sym.u0.roundToInt(), sym.row * 40),
                srcSize = IntSize((sym.u1 - sym.u0).roundToInt().coerceAtLeast(1), 40),
                dstOffset = IntOffset((px * unit).roundToInt(), (y * unit).roundToInt()),
                dstSize = IntSize((sym.width * scale * unit).roundToInt().coerceAtLeast(1), (40f * scale * unit).roundToInt().coerceAtLeast(1)),
                alpha = alpha,
                colorFilter = tint,
            )
            px += (sym.width - 3f) * scale
        } else {
            val size = Ps2ComposeFont.OTHER_SIZE * scale * unit
            val bx = (px + 1.5f * scale) * unit
            val by = (y + Ps2ComposeFont.OTHER_BASELINE * scale) * unit
            drawIntoCanvas { canvas ->
                val stroke = font.otherStroke.apply {
                    textSize = size
                    strokeWidth = 3f * scale * unit
                    this.color = Color.Black.copy(alpha = alpha).toArgb()
                }
                val fill = font.otherFill.apply {
                    textSize = size
                    this.color = color.copy(alpha = alpha * color.alpha).toArgb()
                }
                font.oneLetter[0] = ch
                canvas.nativeCanvas.drawText(font.oneLetter, 0, 1, bx, by, stroke)
                canvas.nativeCanvas.drawText(font.oneLetter, 0, 1, bx, by, fill)
            }
            px += font.otherWidth(ch) * scale
        }
    }
}

/** [ps2Text] centred on [cx]. */
fun DrawScope.ps2TextCentred(font: Ps2ComposeFont, text: String, cx: Float, y: Float, unit: Float, color: Color, scale: Float = 1f, alpha: Float = 1f) =
    ps2Text(font, text, cx - font.width(text, scale) / 2f, y, unit, color, scale, alpha)

/** [ps2Text] ending at [right]. */
fun DrawScope.ps2TextRight(font: Ps2ComposeFont, text: String, right: Float, y: Float, unit: Float, color: Color, scale: Float = 1f, alpha: Float = 1f) =
    ps2Text(font, text, right - font.width(text, scale), y, unit, color, scale, alpha)

