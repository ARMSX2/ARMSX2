// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import com.armsx2.gamepanel.GameGauges
import com.armsx2.gamepanel.GamePanelFit
import com.armsx2.gamepanel.GamePanelFrame
import com.armsx2.gamepanel.Pen
import com.armsx2.gamepanel.Pictures
import org.jetbrains.skia.Font
import org.jetbrains.skia.FontMgr
import org.jetbrains.skia.FontStyle
import org.jetbrains.skia.Image
import org.jetbrains.skia.RRect
import org.jetbrains.skia.Rect as Bounds
import org.jetbrains.skia.SamplingMode

internal fun panelFace(family: String) = FontMgr.default.matchFamilyStyle(family, FontStyle.NORMAL)
    ?: FontMgr.default.matchFamilyStyle("Roboto", FontStyle.NORMAL)

internal fun setPanelFace(font: Font, face: Typeface?) {
    val chosen = face ?: Typeface.DEFAULT
    font.setTypeface(chosen.face)
    font.isEmboldened = chosen.style and Typeface.BOLD != 0
    font.skewX = if (chosen.style and Typeface.ITALIC != 0) -.25f else 0f
}

/** Keep the hit regions in the coordinates of the last drawing. */
internal class PanelDrawing {
    private val pen = Pen()
    private var fit = GamePanelFit(0, 0)

    fun draw(target: org.jetbrains.skia.Canvas, width: Int, height: Int, gauges: GameGauges,
             frame: GamePanelFrame, pictures: Pictures) {
        require(width > 0 && height > 0)
        fit = GamePanelFit(width, height)
        target.save()
        try {
            target.translate(fit.offsetX, fit.offsetY)
            target.scale(fit.scale, fit.scale)
            pen.canvas = PanelCanvas(target)
            pen.pictures = pictures
            pen.gameFont = gauges.gameFont
            pen.left = fit.left
            pen.top = fit.top
            pen.right = fit.right
            pen.bottom = fit.bottom
            pen.places.clear()
            with(gauges) {
                pen.ground()
                pen.draw(frame)
            }
        } finally {
            target.restore()
        }
    }

    fun tap(x: Float, y: Float, held: Boolean) = pen.tap(fit.x(x), fit.y(y), held)
}

private class PanelCanvas(private val target: org.jetbrains.skia.Canvas) : Canvas() {
    override fun save() = target.save()
    override fun restore() { target.restore() }
    override fun translate(dx: Float, dy: Float) { target.translate(dx, dy) }
    override fun rotate(degrees: Float) { target.rotate(degrees) }
    override fun scale(sx: Float, sy: Float) { target.scale(sx, sy) }
    override fun clipPath(path: Path) = path.builder.snapshot().use {
        target.clipPath(it)
        !it.isEmpty
    }
    override fun drawPath(path: Path, paint: Paint) {
        path.builder.snapshot().use { target.drawPath(it, paint.brush) }
    }
    override fun clipRect(l: Float, t: Float, r: Float, b: Float): Boolean {
        target.clipRect(Bounds(l, t, r, b))
        return l < r && t < b
    }

    override fun drawColor(color: Int) { target.clear(color) }
    override fun drawPaint(p: Paint) { target.drawPaint(p.brush) }
    override fun drawCircle(x: Float, y: Float, radius: Float, p: Paint) { target.drawCircle(x, y, radius, p.brush) }
    override fun drawLine(x: Float, y: Float, x2: Float, y2: Float, p: Paint) { target.drawLine(x, y, x2, y2, p.brush) }
    override fun drawRect(l: Float, t: Float, r: Float, b: Float, p: Paint) { target.drawRect(Bounds(l, t, r, b), p.brush) }
    override fun drawRoundRect(l: Float, t: Float, r: Float, b: Float, rx: Float, ry: Float, p: Paint) {
        target.drawRRect(RRect.makeLTRB(l, t, r, b, rx, ry), p.brush)
    }

    override fun drawText(text: String, x: Float, y: Float, p: Paint) {
        val start = when (p.textAlign) {
            Paint.Align.LEFT -> x
            Paint.Align.RIGHT -> x - p.measureText(text)
            Paint.Align.CENTER -> x - p.measureText(text) / 2
        }
        target.drawString(text, start, y, p.font, p.brush)
    }

    override fun drawBitmap(bitmap: Bitmap, src: Rect?, dst: RectF, paint: Paint?) {
        val from = if (src == null) Bounds.makeWH(bitmap.width.toFloat(), bitmap.height.toFloat())
            else Bounds(src.left.toFloat(), src.top.toFloat(), src.right.toFloat(), src.bottom.toFloat())
        val to = Bounds(dst.left, dst.top, dst.right, dst.bottom)
        val linear = (paint?.flags ?: 0) and Paint.FILTER_BITMAP_FLAG != 0
        Image.makeFromBitmap(bitmap.skia).use {
            target.drawImageRect(it, from, to, if (linear) SamplingMode.LINEAR else SamplingMode.DEFAULT, paint?.brush, true)
        }
    }
}
