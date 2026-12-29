// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics

import com.armsx2.gamepanel.DrawStream
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.PI
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

class Rect(var left: Int = 0, var top: Int = 0, var right: Int = 0, var bottom: Int = 0) {
    fun width(): Int = right - left
    fun height(): Int = bottom - top
    val isEmpty: Boolean get() = left >= right || top >= bottom

    fun set(left: Int, top: Int, right: Int, bottom: Int) {
        this.left = left
        this.top = top
        this.right = right
        this.bottom = bottom
    }

    fun union(x: Int, y: Int) {
        if (isEmpty) {
            left = x
            top = y
            right = x + 1
            bottom = y + 1
        } else {
            if (x < left) left = x
            if (y < top) top = y
            if (x > right) right = x
            if (y > bottom) bottom = y
        }
    }

    fun union(l: Int, t: Int, r: Int, b: Int) {
        if (l < r && t < b) {
            if (isEmpty) {
                left = l; top = t; right = r; bottom = b
            } else {
                if (l < left) left = l
                if (t < top) top = t
                if (r > right) right = r
                if (b > bottom) bottom = b
            }
        }
    }
}

class RectF(var left: Float = 0f, var top: Float = 0f, var right: Float = 0f, var bottom: Float = 0f) {
    fun width(): Float = right - left
    fun height(): Float = bottom - top
    val isEmpty: Boolean get() = left >= right || top >= bottom

    fun set(left: Float, top: Float, right: Float, bottom: Float) {
        this.left = left
        this.top = top
        this.right = right
        this.bottom = bottom
    }
}

class Matrix {
    var sx: Float = 1f
        private set
    var sy: Float = 1f
        private set
    var tx: Float = 0f
        private set
    var ty: Float = 0f
        private set

    fun setScale(sx: Float, sy: Float) {
        this.sx = sx
        this.sy = sy
        this.tx = 0f
        this.ty = 0f
    }

    fun postTranslate(dx: Float, dy: Float) {
        tx += dx
        ty += dy
    }

    internal fun copy(): Matrix = Matrix().also {
        it.sx = sx; it.sy = sy; it.tx = tx; it.ty = ty
    }
}

object PorterDuff {
    enum class Mode { SRC_IN }
}

open class ColorFilter

class PorterDuffColorFilter(val color: Int, val mode: PorterDuff.Mode) : ColorFilter()

open class Shader {
    enum class TileMode { CLAMP, REPEAT, MIRROR }

    internal var localMatrix: Matrix? = null

    fun setLocalMatrix(localM: Matrix?) {
        localMatrix = localM?.copy()
    }
}

class LinearGradient(
    val x0: Float,
    val y0: Float,
    val x1: Float,
    val y1: Float,
    val colors: IntArray,
    val positions: FloatArray?,
    val tile: TileMode,
) : Shader() {
    constructor(x0: Float, y0: Float, x1: Float, y1: Float, color0: Int, color1: Int, tile: TileMode) :
        this(x0, y0, x1, y1, intArrayOf(color0, color1), null, tile)
}

class RadialGradient(
    val centerX: Float,
    val centerY: Float,
    val radius: Float,
    val colors: IntArray,
    val stops: FloatArray?,
    val tile: TileMode,
) : Shader() {
    constructor(centerX: Float, centerY: Float, radius: Float, centerColor: Int, edgeColor: Int, tile: TileMode) :
        this(centerX, centerY, radius, intArrayOf(centerColor, edgeColor), null, tile)
}

class BitmapShader(
    val bitmap: Bitmap,
    val tileX: TileMode,
    val tileY: TileMode,
) : Shader()

class Typeface private constructor(val family: String, val style: Int) {
    companion object {
        const val NORMAL = 0
        const val BOLD = 1
        const val ITALIC = 2
        const val BOLD_ITALIC = 3

        val DEFAULT = Typeface("sans-serif", NORMAL)

        fun create(familyName: String?, style: Int): Typeface =
            Typeface(familyName ?: "sans-serif", style)
    }
}

class Bitmap private constructor(
    val width: Int,
    val height: Int,
    internal val pixels: IntArray,
) {
    enum class Config { ARGB_8888 }

    internal val id: Int = nextId.incrementAndGet()
    internal var version: Int = 1
        private set

    internal fun markDirty() {
        version++
    }

    fun getPixels(pixels: IntArray, offset: Int, stride: Int, x: Int, y: Int, width: Int, height: Int) {
        for (row in 0 until height) {
            val sy = y + row
            if (sy < 0 || sy >= this.height) continue
            System.arraycopy(this.pixels, sy * this.width + x, pixels, offset + row * stride, width)
        }
    }

    fun setPixels(pixels: IntArray, offset: Int, stride: Int, x: Int, y: Int, width: Int, height: Int) {
        for (row in 0 until height) {
            val dy = y + row
            if (dy < 0 || dy >= this.height) continue
            System.arraycopy(pixels, offset + row * stride, this.pixels, dy * this.width + x, width)
        }
        markDirty()
    }

    companion object {
        private val nextId = AtomicInteger(0)

        fun createBitmap(width: Int, height: Int, config: Config): Bitmap =
            Bitmap(max(1, width), max(1, height), IntArray(max(1, width) * max(1, height)))

        fun createBitmap(colors: IntArray, width: Int, height: Int, config: Config): Bitmap {
            val w = max(1, width)
            val h = max(1, height)
            val copy = IntArray(w * h)
            System.arraycopy(colors, 0, copy, 0, min(colors.size, copy.size))
            return Bitmap(w, h, copy)
        }

        fun createBitmap(source: Bitmap, x: Int, y: Int, width: Int, height: Int): Bitmap {
            val w = max(1, width)
            val h = max(1, height)
            val out = IntArray(w * h)
            source.getPixels(out, 0, w, x, y, w, h)
            return Bitmap(w, h, out)
        }
    }
}

class Path {
    enum class Direction { CW, CCW }

    internal companion object {
        const val CMD_MOVE = 0
        const val CMD_LINE = 1
        const val CMD_QUAD = 2
        const val CMD_CUBIC = 3
        const val CMD_CIRCLE = 4
        const val CMD_CLOSE = 5
    }

    internal var cmds = ByteArray(32)
    internal var cmdCount = 0
    internal var coords = FloatArray(64)
    internal var coordCount = 0

    private fun pushCmd(cmd: Int) {
        if (cmdCount == cmds.size) cmds = cmds.copyOf(cmds.size * 2)
        cmds[cmdCount++] = cmd.toByte()
    }

    private fun ensureCoords(n: Int) {
        if (coordCount + n > coords.size) {
            var cap = coords.size * 2
            while (cap < coordCount + n) cap *= 2
            coords = coords.copyOf(cap)
        }
    }

    fun rewind() {
        cmdCount = 0
        coordCount = 0
    }

    fun reset() = rewind()

    fun moveTo(x: Float, y: Float) {
        pushCmd(CMD_MOVE)
        ensureCoords(2)
        coords[coordCount++] = x
        coords[coordCount++] = y
    }

    fun lineTo(x: Float, y: Float) {
        pushCmd(CMD_LINE)
        ensureCoords(2)
        coords[coordCount++] = x
        coords[coordCount++] = y
    }

    fun quadTo(x1: Float, y1: Float, x2: Float, y2: Float) {
        pushCmd(CMD_QUAD)
        ensureCoords(4)
        coords[coordCount++] = x1
        coords[coordCount++] = y1
        coords[coordCount++] = x2
        coords[coordCount++] = y2
    }

    fun cubicTo(x1: Float, y1: Float, x2: Float, y2: Float, x3: Float, y3: Float) {
        pushCmd(CMD_CUBIC)
        ensureCoords(6)
        coords[coordCount++] = x1
        coords[coordCount++] = y1
        coords[coordCount++] = x2
        coords[coordCount++] = y2
        coords[coordCount++] = x3
        coords[coordCount++] = y3
    }

    fun addCircle(x: Float, y: Float, radius: Float, dir: Direction) {
        pushCmd(CMD_CIRCLE)
        ensureCoords(3)
        coords[coordCount++] = x
        coords[coordCount++] = y
        coords[coordCount++] = radius
    }

    fun close() {
        pushCmd(CMD_CLOSE)
    }
}

class Paint(flags: Int = 0) {
    enum class Style { FILL, STROKE, FILL_AND_STROKE }
    enum class Cap { BUTT, ROUND, SQUARE }
    enum class Join { MITER, ROUND, BEVEL }
    enum class Align { LEFT, CENTER, RIGHT }

    var isAntiAlias: Boolean = (flags and ANTI_ALIAS_FLAG) != 0
    var isFilterBitmap: Boolean = (flags and FILTER_BITMAP_FLAG) != 0
    var color: Int = 0xff000000.toInt()
    var style: Style = Style.FILL
    var strokeWidth: Float = 0f
    var strokeCap: Cap = Cap.BUTT
    var strokeJoin: Join = Join.MITER
    var textSize: Float = 12f
    var textAlign: Align = Align.LEFT
    var typeface: Typeface? = null
    var shader: Shader? = null
    var colorFilter: ColorFilter? = null

    interface TextMeasurer {
        fun measure(text: String, size: Float, family: String, style: Int): Float
    }

    fun measureText(text: String): Float {
        if (text.isEmpty()) return 0f
        val tf = typeface ?: Typeface.DEFAULT
        return textMeasurer.measure(text, textSize, tf.family, tf.style)
    }

    companion object {
        const val ANTI_ALIAS_FLAG = 1
        const val FILTER_BITMAP_FLAG = 2

        val FALLBACK_MEASURER: TextMeasurer = object : TextMeasurer {
            override fun measure(text: String, size: Float, family: String, style: Int): Float =
                fallbackMeasureText(text, size, family, style)
        }

        @Volatile
        @JvmField
        var textMeasurer: TextMeasurer = FALLBACK_MEASURER

        internal fun fallbackMeasureText(text: String, size: Float, family: String, style: Int): Float {
            val boldBoost = if ((style and Typeface.BOLD) != 0) 1.05f else 1.0f
            var total = 0f
            for (ch in text) {
                total += when {
                    ch == ' ' -> 0.28f
                    ch in "iIl1!|.,:;'" -> 0.30f
                    ch in "fjrt()[]{}/-" -> 0.38f
                    ch in "mwMW@" -> 0.88f
                    ch.isUpperCase() -> 0.66f
                    ch.isDigit() -> 0.56f
                    else -> 0.54f
                }
            }
            return total * size * boldBoost
        }
    }
}

class Canvas {
    private val stream: DrawStream?
    private val targetBitmap: Bitmap?

    // Software transform stack used only for offscreen Canvas(bitmap) construction in pictures().
    private data class SwState(var flipY: Boolean = false, var pivotY: Float = 0f, var tx: Float = 0f, var ty: Float = 0f)
    private val swStack = ArrayList<SwState>()
    private var swState = SwState()

    constructor() {
        stream = null
        targetBitmap = null
    }

    constructor(bitmap: Bitmap) {
        stream = null
        targetBitmap = bitmap
    }

    internal constructor(drawStream: DrawStream) {
        stream = drawStream
        targetBitmap = null
    }

    fun save(): Int {
        stream?.writeSave()
        if (targetBitmap != null) swStack.add(swState.copy())
        return swStack.size
    }

    fun restore() {
        stream?.writeRestore()
        if (targetBitmap != null && swStack.isNotEmpty()) swState = swStack.removeAt(swStack.size - 1)
    }

    fun translate(dx: Float, dy: Float) {
        stream?.writeTranslate(dx, dy)
        if (targetBitmap != null) {
            swState.tx += dx
            swState.ty += dy
        }
    }

    fun scale(sx: Float, sy: Float) {
        stream?.writeScale(sx, sy)
    }

    fun scale(sx: Float, sy: Float, px: Float, py: Float) {
        stream?.writeScalePivot(sx, sy, px, py)
        if (targetBitmap != null && sx == 1f && sy == -1f) {
            swState.flipY = !swState.flipY
            swState.pivotY = py
        }
    }

    fun rotate(degrees: Float) {
        stream?.writeRotate(degrees)
    }

    fun rotate(degrees: Float, px: Float, py: Float) {
        stream?.writeRotatePivot(degrees, px, py)
    }

    fun clipRect(left: Float, top: Float, right: Float, bottom: Float): Boolean {
        stream?.writeClipRect(left, top, right, bottom)
        return true
    }

    fun clipPath(path: Path): Boolean {
        stream?.writeClipPath(path)
        return true
    }

    fun drawColor(color: Int) {
        stream?.writeDrawColor(color)
        targetBitmap?.let { bmp ->
            bmp.pixels.fill(color)
            bmp.markDirty()
        }
    }

    fun drawPaint(paint: Paint) {
        stream?.writeDrawPaint(paint)
    }

    fun drawRect(left: Float, top: Float, right: Float, bottom: Float, paint: Paint) {
        stream?.writeDrawRect(left, top, right, bottom, paint)
    }

    fun drawRoundRect(left: Float, top: Float, right: Float, bottom: Float, rx: Float, ry: Float, paint: Paint) {
        stream?.writeDrawRoundRect(left, top, right, bottom, rx, ry, paint)
    }

    fun drawCircle(cx: Float, cy: Float, radius: Float, paint: Paint) {
        stream?.writeDrawCircle(cx, cy, radius, paint)
    }

    fun drawLine(startX: Float, startY: Float, stopX: Float, stopY: Float, paint: Paint) {
        stream?.writeDrawLine(startX, startY, stopX, stopY, paint)
    }

    fun drawPath(path: Path, paint: Paint) {
        stream?.writeDrawPath(path, paint)
    }

    fun drawText(text: String, x: Float, y: Float, paint: Paint) {
        stream?.writeDrawText(text, x, y, paint)
    }

    fun drawBitmap(bitmap: Bitmap, left: Float, top: Float, paint: Paint?) {
        stream?.writeDrawBitmap(
            bitmap, false, 0, 0, bitmap.width, bitmap.height,
            left, top, left + bitmap.width, top + bitmap.height, paint,
        )
        targetBitmap?.let { dst ->
            blitSoftware(
                bitmap, 0, 0, bitmap.width, bitmap.height,
                dst, left + swState.tx, top + swState.ty,
                left + swState.tx + bitmap.width, top + swState.ty + bitmap.height,
                paint?.isFilterBitmap == true,
            )
        }
    }

    fun drawBitmap(bitmap: Bitmap, src: Rect?, dst: Rect, paint: Paint?) {
        val sx0 = src?.left ?: 0
        val sy0 = src?.top ?: 0
        val sx1 = src?.right ?: bitmap.width
        val sy1 = src?.bottom ?: bitmap.height
        stream?.writeDrawBitmap(
            bitmap, src != null, sx0, sy0, sx1, sy1,
            dst.left.toFloat(), dst.top.toFloat(), dst.right.toFloat(), dst.bottom.toFloat(), paint,
        )
        targetBitmap?.let { target ->
            blitSoftware(
                bitmap, sx0, sy0, sx1, sy1,
                target, dst.left + swState.tx, dst.top + swState.ty,
                dst.right + swState.tx, dst.bottom + swState.ty,
                paint?.isFilterBitmap == true,
            )
        }
    }

    fun drawBitmap(bitmap: Bitmap, src: Rect?, dst: RectF, paint: Paint?) {
        val sx0 = src?.left ?: 0
        val sy0 = src?.top ?: 0
        val sx1 = src?.right ?: bitmap.width
        val sy1 = src?.bottom ?: bitmap.height
        stream?.writeDrawBitmap(
            bitmap, src != null, sx0, sy0, sx1, sy1,
            dst.left, dst.top, dst.right, dst.bottom, paint,
        )
        targetBitmap?.let { target ->
            blitSoftware(
                bitmap, sx0, sy0, sx1, sy1,
                target, dst.left + swState.tx, dst.top + swState.ty,
                dst.right + swState.tx, dst.bottom + swState.ty,
                paint?.isFilterBitmap == true,
            )
        }
    }

    private fun blitSoftware(
        src: Bitmap, sx0: Int, sy0: Int, sx1: Int, sy1: Int,
        dst: Bitmap, dx0: Float, dy0: Float, dx1: Float, dy1: Float,
        filter: Boolean,
    ) {
        val sw = sx1 - sx0
        val sh = sy1 - sy0
        val dw = dx1 - dx0
        val dh = dy1 - dy0
        if (sw <= 0 || sh <= 0 || dw <= 0f || dh <= 0f) return

        val xStart = max(0, floor(dx0).toInt())
        val xEnd = min(dst.width, ceil(dx1).toInt())
        val yStart = max(0, floor(dy0).toInt())
        val yEnd = min(dst.height, ceil(dy1).toInt())

        for (dy in yStart until yEnd) {
            val uY = (dy + 0.5f - dy0) / dh
            val sampleY = sy0 + uY * sh - 0.5f
            val outY = if (swState.flipY) (2f * swState.pivotY - 1f - dy).toInt() else dy
            if (outY < 0 || outY >= dst.height) continue
            for (dx in xStart until xEnd) {
                val uX = (dx + 0.5f - dx0) / dw
                val sampleX = sx0 + uX * sw - 0.5f
                val pixel = if (filter) sampleBilinear(src, sampleX, sampleY, sx0, sy0, sx1, sy1)
                else sampleNearest(src, sampleX, sampleY, sx0, sy0, sx1, sy1)
                dst.pixels[outY * dst.width + dx] = blendOver(dst.pixels[outY * dst.width + dx], pixel)
            }
        }
        dst.markDirty()
    }

    private fun sampleNearest(bmp: Bitmap, x: Float, y: Float, x0: Int, y0: Int, x1: Int, y1: Int): Int {
        val ix = (x + 0.5f).toInt().coerceIn(max(0, x0), min(bmp.width - 1, x1 - 1))
        val iy = (y + 0.5f).toInt().coerceIn(max(0, y0), min(bmp.height - 1, y1 - 1))
        return bmp.pixels[iy * bmp.width + ix]
    }

    private fun sampleBilinear(bmp: Bitmap, x: Float, y: Float, x0: Int, y0: Int, x1: Int, y1: Int): Int {
        val minX = max(0, x0); val maxX = min(bmp.width - 1, x1 - 1)
        val minY = max(0, y0); val maxY = min(bmp.height - 1, y1 - 1)
        val fx = floor(x).toInt()
        val fy = floor(y).toInt()
        val tx = (x - fx).coerceIn(0f, 1f)
        val ty = (y - fy).coerceIn(0f, 1f)
        val xA = fx.coerceIn(minX, maxX); val xB = (fx + 1).coerceIn(minX, maxX)
        val yA = fy.coerceIn(minY, maxY); val yB = (fy + 1).coerceIn(minY, maxY)
        val c00 = bmp.pixels[yA * bmp.width + xA]
        val c10 = bmp.pixels[yA * bmp.width + xB]
        val c01 = bmp.pixels[yB * bmp.width + xA]
        val c11 = bmp.pixels[yB * bmp.width + xB]
        val w00 = (1f - tx) * (1f - ty)
        val w10 = tx * (1f - ty)
        val w01 = (1f - tx) * ty
        val w11 = tx * ty
        val a00 = (c00 ushr 24) * w00
        val a10 = (c10 ushr 24) * w10
        val a01 = (c01 ushr 24) * w01
        val a11 = (c11 ushr 24) * w11
        val aSum = a00 + a10 + a01 + a11
        val a = (aSum + 0.5f).toInt().coerceIn(0, 255)
        if (a == 0 || aSum <= 0f) return 0
        val invA = 1f / aSum
        val r = (((c00 shr 16 and 0xff) * a00 + (c10 shr 16 and 0xff) * a10 +
            (c01 shr 16 and 0xff) * a01 + (c11 shr 16 and 0xff) * a11) * invA + 0.5f).toInt().coerceIn(0, 255)
        val g = (((c00 shr 8 and 0xff) * a00 + (c10 shr 8 and 0xff) * a10 +
            (c01 shr 8 and 0xff) * a01 + (c11 shr 8 and 0xff) * a11) * invA + 0.5f).toInt().coerceIn(0, 255)
        val b = (((c00 and 0xff) * a00 + (c10 and 0xff) * a10 +
            (c01 and 0xff) * a01 + (c11 and 0xff) * a11) * invA + 0.5f).toInt().coerceIn(0, 255)
        return (a shl 24) or (r shl 16) or (g shl 8) or b
    }

    private fun blendOver(dst: Int, src: Int): Int {
        val sa = src ushr 24
        if (sa == 0) return dst
        if (sa == 255 || (dst ushr 24) == 0) return src
        val da = dst ushr 24
        val inv = 255 - sa
        val outA = sa + (da * inv + 127) / 255
        if (outA == 0) return 0
        val r = (((src shr 16 and 0xff) * sa * 255 + (dst shr 16 and 0xff) * da * inv) / (outA * 255)).coerceIn(0, 255)
        val g = (((src shr 8 and 0xff) * sa * 255 + (dst shr 8 and 0xff) * da * inv) / (outA * 255)).coerceIn(0, 255)
        val b = (((src and 0xff) * sa * 255 + (dst and 0xff) * da * inv) / (outA * 255)).coerceIn(0, 255)
        return (outA shl 24) or (r shl 16) or (g shl 8) or b
    }
}
