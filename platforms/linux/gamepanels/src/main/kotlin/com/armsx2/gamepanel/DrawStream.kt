// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuffColorFilter
import android.graphics.RadialGradient
import android.graphics.Shader

/**
 * Compact little-endian binary command buffer (magic "GP2D", version 1) decoded by C++ QPainter.
 * Bitmaps are uploaded lazily once per (id, version) so steady-state frames carry only vector ops.
 */
internal class DrawStream {
    private var buf = ByteArray(16384)
    var size: Int = 0
        private set

    // Tracks which bitmap versions have already been sent to the host renderer.
    private val uploadedBitmaps = HashMap<Int, Int>()
    private var pendingClearBitmaps = false

    fun clearBitmapCache() {
        uploadedBitmaps.clear()
        pendingClearBitmaps = true
    }

    fun reset() {
        size = 0
        writeInt(MAGIC)
        writeInt(VERSION)
        if (pendingClearBitmaps) {
            writeByte(OP_CLEAR_BITMAPS)
            pendingClearBitmaps = false
        }
    }

    fun bytes(): ByteArray = buf

    private fun ensure(extra: Int) {
        val needed = size + extra
        if (needed <= buf.size) return
        var cap = buf.size * 2
        while (cap < needed) cap *= 2
        buf = buf.copyOf(cap)
    }

    private fun writeByte(v: Int) {
        ensure(1)
        buf[size++] = v.toByte()
    }

    private fun writeInt(v: Int) {
        ensure(4)
        buf[size++] = (v and 0xff).toByte()
        buf[size++] = (v ushr 8 and 0xff).toByte()
        buf[size++] = (v ushr 16 and 0xff).toByte()
        buf[size++] = (v ushr 24 and 0xff).toByte()
    }

    private fun writeFloat(v: Float) = writeInt(v.toRawBits())

    private fun writeString(s: String) {
        val utf8 = s.toByteArray(Charsets.UTF_8)
        writeInt(utf8.size)
        ensure(utf8.size)
        System.arraycopy(utf8, 0, buf, size, utf8.size)
        size += utf8.size
    }

    private fun ensureBitmapUploaded(bitmap: Bitmap) {
        if (uploadedBitmaps[bitmap.id] == bitmap.version) return
        uploadedBitmaps[bitmap.id] = bitmap.version
        val pixels = bitmap.pixels
        writeByte(OP_UPLOAD_BITMAP)
        writeInt(bitmap.id)
        writeInt(bitmap.width)
        writeInt(bitmap.height)
        ensure(pixels.size * 4)
        for (px in pixels) {
            buf[size++] = (px and 0xff).toByte()
            buf[size++] = (px ushr 8 and 0xff).toByte()
            buf[size++] = (px ushr 16 and 0xff).toByte()
            buf[size++] = (px ushr 24 and 0xff).toByte()
        }
    }

    private fun preparePaint(paint: Paint) {
        val shader = paint.shader
        if (shader is BitmapShader) ensureBitmapUploaded(shader.bitmap)
    }

    private fun writePaint(paint: Paint) {
        val shader = paint.shader
        writeInt(paint.color)
        writeByte(paint.style.ordinal)
        writeFloat(paint.strokeWidth)
        writeByte(paint.strokeCap.ordinal)
        writeByte(paint.strokeJoin.ordinal)
        writeByte(if (paint.isAntiAlias) 1 else 0)
        val cf = paint.colorFilter as? PorterDuffColorFilter
        writeInt(cf?.color ?: 0)
        when (shader) {
            null -> writeByte(SHADER_NONE)
            is LinearGradient -> {
                writeByte(SHADER_LINEAR)
                writeFloat(shader.x0); writeFloat(shader.y0)
                writeFloat(shader.x1); writeFloat(shader.y1)
                writeInt(shader.colors.size)
                for (c in shader.colors) writeInt(c)
                val pos = shader.positions
                writeByte(if (pos != null) 1 else 0)
                if (pos != null) for (p in pos) writeFloat(p)
            }
            is RadialGradient -> {
                writeByte(SHADER_RADIAL)
                writeFloat(shader.centerX); writeFloat(shader.centerY); writeFloat(shader.radius)
                writeInt(shader.colors.size)
                for (c in shader.colors) writeInt(c)
                val stops = shader.stops
                writeByte(if (stops != null) 1 else 0)
                if (stops != null) for (p in stops) writeFloat(p)
            }
            is BitmapShader -> {
                writeByte(SHADER_BITMAP)
                writeInt(shader.bitmap.id)
                writeByte(shader.tileX.ordinal)
                writeByte(shader.tileY.ordinal)
                val m = shader.localMatrix
                writeFloat(m?.sx ?: 1f); writeFloat(m?.sy ?: 1f)
                writeFloat(m?.tx ?: 0f); writeFloat(m?.ty ?: 0f)
            }
            else -> writeByte(SHADER_NONE)
        }
    }

    private fun writePathData(path: Path) {
        writeInt(path.cmdCount)
        ensure(path.cmdCount)
        System.arraycopy(path.cmds, 0, buf, size, path.cmdCount)
        size += path.cmdCount
        writeInt(path.coordCount)
        for (i in 0 until path.coordCount) writeFloat(path.coords[i])
    }

    fun writeSave() = writeByte(OP_SAVE)
    fun writeRestore() = writeByte(OP_RESTORE)

    fun writeTranslate(dx: Float, dy: Float) {
        writeByte(OP_TRANSLATE); writeFloat(dx); writeFloat(dy)
    }

    fun writeScale(sx: Float, sy: Float) {
        writeByte(OP_SCALE); writeFloat(sx); writeFloat(sy)
    }

    fun writeScalePivot(sx: Float, sy: Float, px: Float, py: Float) {
        writeByte(OP_SCALE_PIVOT); writeFloat(sx); writeFloat(sy); writeFloat(px); writeFloat(py)
    }

    fun writeRotate(degrees: Float) {
        writeByte(OP_ROTATE); writeFloat(degrees)
    }

    fun writeRotatePivot(degrees: Float, px: Float, py: Float) {
        writeByte(OP_ROTATE_PIVOT); writeFloat(degrees); writeFloat(px); writeFloat(py)
    }

    fun writeClipRect(l: Float, t: Float, r: Float, b: Float) {
        writeByte(OP_CLIP_RECT); writeFloat(l); writeFloat(t); writeFloat(r); writeFloat(b)
    }

    fun writeClipPath(path: Path) {
        writeByte(OP_CLIP_PATH); writePathData(path)
    }

    fun writeDrawColor(color: Int) {
        writeByte(OP_DRAW_COLOR); writeInt(color)
    }

    fun writeDrawPaint(paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_PAINT); writePaint(paint)
    }

    fun writeDrawRect(l: Float, t: Float, r: Float, b: Float, paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_RECT); writeFloat(l); writeFloat(t); writeFloat(r); writeFloat(b); writePaint(paint)
    }

    fun writeDrawRoundRect(l: Float, t: Float, r: Float, b: Float, rx: Float, ry: Float, paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_ROUND_RECT)
        writeFloat(l); writeFloat(t); writeFloat(r); writeFloat(b); writeFloat(rx); writeFloat(ry)
        writePaint(paint)
    }

    fun writeDrawCircle(cx: Float, cy: Float, radius: Float, paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_CIRCLE); writeFloat(cx); writeFloat(cy); writeFloat(radius); writePaint(paint)
    }

    fun writeDrawLine(x0: Float, y0: Float, x1: Float, y1: Float, paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_LINE); writeFloat(x0); writeFloat(y0); writeFloat(x1); writeFloat(y1); writePaint(paint)
    }

    fun writeDrawPath(path: Path, paint: Paint) {
        preparePaint(paint)
        writeByte(OP_DRAW_PATH); writePathData(path); writePaint(paint)
    }

    fun writeDrawText(text: String, x: Float, y: Float, paint: Paint) {
        writeByte(OP_DRAW_TEXT)
        writeFloat(x); writeFloat(y)
        writeFloat(paint.textSize)
        writeByte(paint.textAlign.ordinal)
        val tf = paint.typeface ?: android.graphics.Typeface.DEFAULT
        writeByte(tf.style)
        writeString(tf.family)
        writeInt(paint.color)
        writeString(text)
    }

    fun writeDrawBitmap(
        bitmap: Bitmap, hasSrc: Boolean, sx0: Int, sy0: Int, sx1: Int, sy1: Int,
        dx0: Float, dy0: Float, dx1: Float, dy1: Float, paint: Paint?,
    ) {
        ensureBitmapUploaded(bitmap)
        writeByte(OP_DRAW_BITMAP)
        writeInt(bitmap.id)
        writeByte(if (hasSrc) 1 else 0)
        writeInt(sx0); writeInt(sy0); writeInt(sx1); writeInt(sy1)
        writeFloat(dx0); writeFloat(dy0); writeFloat(dx1); writeFloat(dy1)
        writeByte(if (paint?.isFilterBitmap == true) 1 else 0)
        val cf = paint?.colorFilter as? PorterDuffColorFilter
        writeInt(cf?.color ?: 0)
    }

    companion object {
        const val MAGIC = 0x44325047 // "GP2D"
        const val VERSION = 1

        const val OP_CLEAR_BITMAPS = 1
        const val OP_UPLOAD_BITMAP = 2
        const val OP_SAVE = 3
        const val OP_RESTORE = 4
        const val OP_TRANSLATE = 5
        const val OP_SCALE = 6
        const val OP_SCALE_PIVOT = 7
        const val OP_ROTATE = 8
        const val OP_ROTATE_PIVOT = 9
        const val OP_CLIP_RECT = 10
        const val OP_CLIP_PATH = 11
        const val OP_DRAW_COLOR = 12
        const val OP_DRAW_PAINT = 13
        const val OP_DRAW_RECT = 14
        const val OP_DRAW_ROUND_RECT = 15
        const val OP_DRAW_CIRCLE = 16
        const val OP_DRAW_LINE = 17
        const val OP_DRAW_PATH = 18
        const val OP_DRAW_TEXT = 19
        const val OP_DRAW_BITMAP = 20

        const val SHADER_NONE = 0
        const val SHADER_LINEAR = 1
        const val SHADER_RADIAL = 2
        const val SHADER_BITMAP = 3
    }
}
