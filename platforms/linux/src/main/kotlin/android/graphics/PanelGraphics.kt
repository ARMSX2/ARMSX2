// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics

import org.jetbrains.skia.BlendMode
import org.jetbrains.skia.FilterTileMode
import org.jetbrains.skia.Matrix33
import org.jetbrains.skia.PathBuilder
import org.jetbrains.skia.PathDirection
import org.jetbrains.skia.SamplingMode

class Path {
    enum class Direction { CW, CCW }
    internal val builder = PathBuilder()
    fun rewind() { builder.reset() }
    fun reset() = rewind()
    fun moveTo(x: Float, y: Float) { builder.moveTo(x, y) }
    fun lineTo(x: Float, y: Float) { builder.lineTo(x, y) }
    fun quadTo(x: Float, y: Float, endX: Float, endY: Float) { builder.quadTo(x, y, endX, endY) }
    fun cubicTo(x: Float, y: Float, x2: Float, y2: Float, endX: Float, endY: Float) {
        builder.cubicTo(x, y, x2, y2, endX, endY)
    }
    fun addCircle(x: Float, y: Float, radius: Float, direction: Direction) {
        builder.addCircle(x, y, radius, if (direction == Direction.CW) PathDirection.CLOCKWISE else PathDirection.COUNTER_CLOCKWISE)
    }
    fun close() { builder.closePath() }
}

class BitmapShader(private val bitmap: Bitmap, x: Shader.TileMode, y: Shader.TileMode) : Shader() {
    private val horizontal = FilterTileMode.valueOf(x.name)
    private val vertical = FilterTileMode.valueOf(y.name)
    private val transform = Matrix()

    override fun setLocalMatrix(matrix: Matrix?) {
        transform.setScale(matrix?.sx ?: 1f, matrix?.sy ?: 1f)
        if (matrix != null) transform.postTranslate(matrix.tx, matrix.ty)
    }

    fun make() = with(transform) {
        bitmap.skia.makeShader(horizontal, vertical, SamplingMode.LINEAR,
            Matrix33(sx, 0f, tx, 0f, sy, ty, 0f, 0f, 1f))
    }
}

class PorterDuffColorFilter(color: Int, mode: PorterDuff.Mode) : ColorFilter() {
    val filter = org.jetbrains.skia.ColorFilter.makeBlend(color, BlendMode.valueOf(mode.name))
}

fun applyTint(brush: org.jetbrains.skia.Paint, tint: ColorFilter?) {
    brush.colorFilter = (tint as? PorterDuffColorFilter)?.filter
}

fun applyShader(brush: org.jetbrains.skia.Paint, shader: Shader?) {
    (shader as? BitmapShader)?.make().use { brush.shader = it }
}
