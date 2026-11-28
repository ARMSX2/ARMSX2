package com.armsx2.ui.ps2

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.os.SystemClock
import android.text.Spannable
import android.text.SpannableStringBuilder
import android.text.method.TransformationMethod
import android.text.style.ReplacementSpan
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.TextView
import androidx.compose.ui.graphics.asAndroidBitmap
import kotlin.math.roundToInt

/**
 * The second-screen panel ([com.armsx2.SecondScreen]) in PS2 Mode, as XMB Mode gives ARMSX3's its
 * own look: the Browser's room lit from the top left in the Browser's colour, the BIOS's own letters,
 * and quiet outlined tiles that light cyan while pressed. Outside PS2 Mode nothing changes.
 */
internal object Ps2SecondScreen {
    /** The panel takes this look now: PS2 Mode is up and the BIOS's letters are read. */
    fun active(): Boolean = Ps2Mode.active.value && Ps2Assets.font.value != null

    /** The panel's colours in PS2 Mode: the BIOS's grey text and its cyan choice, dark glass over the room. */
    const val TEXT = 0xFFC8C8C8.toInt()
    const val TEXT_DIM = 0xFF9A9A9A.toInt()
    const val ACCENT = 0xFF3CDCFF.toInt()
    const val BORDER = 0x55FFFFFF
    const val TILE_ACTION = 0x40000000
    const val TILE_STAT = 0x28000000

    /**
     * The Browser's room as the panel's ground: the BIOS's grey lit from the top left (as
     * [browserRoom] draws it), or that light in the Browser's colour as the menus take it: Dynamic's
     * last (the chosen item's, the running game's), Color Cycle turning on the menus' own clock, or
     * the player's own. A change eases over as the menus' rooms do.
     */
    class Room : Drawable() {
        private val paint = Paint()
        /** The colour drawn, easing from [from] to [to] since [easeStart]; the console's grey is white here. */
        private var from = WHITE
        private var to = WHITE
        private var easeStart = 0L
        private val redraw = Runnable { invalidateSelf() }

        override fun draw(canvas: Canvas) {
            val now = SystemClock.uptimeMillis()
            val target = roomColour() ?: WHITE
            val cycling = Ps2BrowserColor.mode.intValue == Ps2BrowserColor.CYCLE
            if (cycling) { from = target; to = target } else if (target != to) { from = colourAt(now); to = target; easeStart = now }
            val col = colourAt(now)
            fun shade(x: Float, l: Int, r: Int) = (l + (r - l) * x).toInt().coerceIn(0, 251)
            fun lit(level: Int, k: Int) = ((level + 4) * k / 255f).toInt().coerceIn(0, 255)
            fun corner(x: Float, top: Boolean): Int {
                val v = if (top) shade(x, 172, 82) else shade(x, 122, 42)
                val b = if (top) shade(x, 172, 72) else shade(x, 122, 32)
                return Color.rgb(lit(v, (col shr 16) and 0xFF), lit(v, (col shr 8) and 0xFF), lit(b, col and 0xFF))
            }
            val l = bounds.left.toFloat(); val t = bounds.top.toFloat()
            val r = bounds.right.toFloat(); val b = bounds.bottom.toFloat()
            val pos = floatArrayOf(l, t, r, t, l, b, r, t, l, b, r, b)
            val cols = intArrayOf(corner(0f, true), corner(1f, true), corner(0f, false), corner(1f, true), corner(0f, false), corner(1f, false))
            canvas.drawVertices(Canvas.VertexMode.TRIANGLES, pos.size, pos, 0, null, 0, cols, 0, null, 0, 0, paint)
            // Drawn again while the colour moves (the panel's own tick sees a setting change).
            if (cycling || now - easeStart < EASE_MS) {
                unscheduleSelf(redraw)
                scheduleSelf(redraw, now + if (cycling) CYCLE_FRAME_MS else EASE_FRAME_MS)
            }
        }

        private fun colourAt(now: Long): Int {
            val x = ((now - easeStart) / EASE_MS.toFloat()).coerceIn(0f, 1f)
            fun ch(shift: Int): Int {
                val a = (from shr shift) and 0xFF
                return (a + (((to shr shift) and 0xFF) - a) * x).roundToInt()
            }
            return (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
        }

        override fun setAlpha(alpha: Int) = Unit
        override fun setColorFilter(colorFilter: ColorFilter?) = Unit
        @Deprecated("Drawable.getOpacity", ReplaceWith(""))
        override fun getOpacity(): Int = PixelFormat.OPAQUE
    }

    /** The Browser's colour as 0xRRGGBB, or null for the BIOS's grey. */
    private fun roomColour(): Int? = when (Ps2BrowserColor.mode.intValue) {
        Ps2BrowserColor.CUSTOM -> Ps2BrowserColor.rgb.intValue
        Ps2BrowserColor.CYCLE -> Color.HSVToColor(floatArrayOf(Ps2BrowserColor.cycleAt(System.nanoTime()) * 360f, 0.55f, 1f)) and 0xFFFFFF
        Ps2BrowserColor.DYNAMIC -> Ps2BrowserColor.dynamicShown.takeIf { it >= 0 }
        else -> null
    }

    /** The grey room is the room lit white; a change of colour eases over as long as the menus' (and is drawn at this pace). */
    private const val WHITE = 0xFFFFFF
    private const val EASE_MS = 400L
    private const val EASE_FRAME_MS = 33L
    private const val CYCLE_FRAME_MS = 66L

    /**
     * Every text on the panel in the BIOS's letters and every button as a PS2 Mode tile: walked once
     * the panel is built, so each line the panel writes later (its clock, its stats) is drawn so too.
     */
    fun dress(view: View, dp: Float) {
        if (view is TextView) {
            view.transformationMethod = Letters
            if (view is Button) {
                view.background = tile(dp)
                view.stateListAnimator = null
                view.setTextColor(
                    android.content.res.ColorStateList(
                        arrayOf(intArrayOf(android.R.attr.state_pressed), intArrayOf()),
                        intArrayOf(ACCENT, TEXT),
                    ),
                )
            }
        }
        if (view is ViewGroup) for (i in 0 until view.childCount) dress(view.getChildAt(i), dp)
    }

    /** A button's face: dark glass with a light edge, the edge cyan while held. */
    private fun tile(dp: Float): Drawable {
        fun face(edge: Int, fill: Int) = GradientDrawable().apply {
            cornerRadius = 8 * dp
            setColor(fill)
            setStroke(maxOf(1, dp.toInt()), edge)
        }
        return StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_pressed), face(ACCENT, 0x55000000))
            addState(intArrayOf(), face(BORDER, TILE_ACTION))
        }
    }

    /**
     * A TextView's text in the BIOS's letters: each word of the ASCII sheet's characters drawn
     * from the sheet, at the view's size and colour; spaces, line breaks and whatever the sheet
     * lacks (the tiles' icons) stay in the view's own font, so lines still wrap between words.
     */
    object Letters : TransformationMethod {
        override fun getTransformation(source: CharSequence?, view: View?): CharSequence? {
            val font = Ps2Assets.font.value ?: return source
            if (source.isNullOrEmpty()) return source
            val out = SpannableStringBuilder(source)
            var i = 0
            fun sheet(ch: Char) = ch != ' ' && ch != '\n' && font.glyphs.index(ch) >= 0
            while (i < source.length) {
                if (!sheet(source[i])) { i++; continue }
                var j = i
                while (j < source.length && sheet(source[j])) j++
                out.setSpan(Glyphs(font), i, j, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE)
                i = j
            }
            return out
        }

        override fun onFocusChanged(view: View?, sourceText: CharSequence?, focused: Boolean, direction: Int, previouslyFocusedRect: Rect?) = Unit
    }

    /**
     * A run of the sheet's characters, a 40-row cell each, sized so the BIOS's capitals stand as
     * tall as the view's own font's would; tinted by the view's colour as the console's vertex
     * colour tints its letters (the dark outline stays dark).
     */
    private class Glyphs(private val font: Ps2ComposeFont) : ReplacementSpan() {
        private val bitmap: Bitmap = font.image.asAndroidBitmap()
        private val draw = Paint(Paint.FILTER_BITMAP_FLAG)
        private val src = Rect()
        private val dst = RectF()

        private fun cell(paint: Paint) = paint.textSize * CELL

        override fun getSize(paint: Paint, text: CharSequence, start: Int, end: Int, fm: Paint.FontMetricsInt?): Int {
            val s = cell(paint) / 40f
            if (fm != null) {
                fm.ascent = -(BASELINE * s).roundToInt(); fm.top = fm.ascent
                fm.descent = ((40f - BASELINE) * s).roundToInt(); fm.bottom = fm.descent
            }
            var w = 0f
            for (k in start until end) w += (font.glyphs.width(font.glyphs.index(text[k])) - 3f) * s
            return (w + 3f * s).roundToInt()
        }

        override fun draw(canvas: Canvas, text: CharSequence, start: Int, end: Int, x: Float, top: Int, y: Int, bottom: Int, paint: Paint) {
            val s = cell(paint) / 40f
            draw.colorFilter = PorterDuffColorFilter(paint.color, PorterDuff.Mode.MULTIPLY)
            draw.alpha = paint.alpha
            val cellTop = y - BASELINE * s
            var px = x
            for (k in start until end) {
                val i = font.glyphs.index(text[k])
                if (i < 0) continue
                val w = font.glyphs.width(i)
                val cy = (i / 8) * 40
                src.set(font.glyphs.u0[i].roundToInt(), cy, font.glyphs.u1[i].roundToInt().coerceAtLeast(font.glyphs.u0[i].roundToInt() + 1), cy + 40)
                dst.set(px, cellTop, px + w * s, cellTop + 40f * s)
                canvas.drawBitmap(bitmap, src, dst, draw)
                px += (w - 3f) * s
            }
        }
    }

    /** A cell against the view's text size, and where in its 40 rows the letters stand on their line. */
    private const val CELL = 1.4f
    private const val BASELINE = 30f
}
