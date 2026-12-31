// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.ColorFilter
import android.graphics.PixelFormat
import android.graphics.drawable.Drawable
import android.view.Display
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration

/** The page of the second-screen panel that shows [GamePanel]'s gauges, at any size and shape. */
@SuppressLint("ViewConstructor")
internal class GamePanelView(context: Context) : View(context) {
    private var fit = GamePanelFit(0, 0)
    var stretch: Boolean = false
        set(value) {
            if (field == value) return
            field = value
            fit = GamePanelFit(width, height, value)
            groundAbove.invalidateSelf()
            invalidate()
        }
    private val pen = Pen()
    private var shownPictures: Pictures? = null
    private var shownRevision = -1
    private var touch: Touch? = null

    /** The background of a view of the same width directly above this one, where the game's ground carries on. */
    val groundAbove: Drawable = object : Drawable() {
        override fun draw(canvas: Canvas) {
            val gauges = GamePanel.gauges ?: return
            val height = bounds.height().toFloat()
            canvas.save()
            canvas.clipRect(bounds)
            canvas.translate(0f, height)
            drawing(canvas, -height, 0f) { with(gauges) { ground() } }
            canvas.restore()
        }

        override fun setAlpha(alpha: Int) = Unit
        override fun setColorFilter(colorFilter: ColorFilter?) = Unit
        @Deprecated("Drawable.getOpacity", ReplaceWith(""))
        override fun getOpacity(): Int = PixelFormat.OPAQUE
    }

    /**
     * Draws again if anything has changed since this view last did, and the ground above when the pictures it is made of
     * are others now. Returns whether it draws.
     */
    fun refresh(): Boolean {
        if (shownRevision == GamePanel.revision) return false
        shownRevision = GamePanel.revision
        invalidate()
        if (shownPictures !== GamePanel.pictures) {
            shownPictures = GamePanel.pictures
            groundAbove.invalidateSelf()
        }
        return true
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        fit = GamePanelFit(w, h, stretch)
        groundAbove.invalidateSelf()
    }

    private var visible = false
    private var lit = false

    /** The display can be off already. The call about its state below comes only when that changes. */
    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        lit = display?.state != Display.STATE_OFF
    }

    /** Called for every way the gauges can come or go: the other page, a closed panel, a display that is gone. */
    override fun onVisibilityAggregated(isVisible: Boolean) {
        super.onVisibilityAggregated(isVisible)
        visible = isVisible
        GamePanel.show(visible, lit)
    }

    /** A display that is only switched off leaves the gauges visible, as far as the call above goes. */
    override fun onScreenStateChanged(screenState: Int) {
        super.onScreenStateChanged(screenState)
        lit = screenState != SCREEN_STATE_OFF
        GamePanel.show(visible, lit)
    }

    /** Draws in the drawing's units. The visible part goes from [from] down to [to], in this view's pixels. */
    private inline fun drawing(canvas: Canvas, from: Float, to: Float, content: Pen.() -> Unit) {
        canvas.save()
        canvas.translate(fit.offsetX, fit.offsetY)
        canvas.scale(fit.scaleX, fit.scaleY)
        pen.canvas = canvas
        pen.pictures = GamePanel.pictures
        pen.gameFont = GamePanel.gauges?.gameFont
        pen.left = fit.left
        pen.top = fit.y(from)
        pen.right = fit.right
        pen.bottom = fit.y(to)
        pen.discToCome = GamePanel.discToCome
        pen.content()
        canvas.restore()
    }

    override fun onDraw(canvas: Canvas) {
        val gauges = GamePanel.gauges ?: return
        drawing(canvas, 0f, height.toFloat()) {
            with(gauges) {
                ground()
                places.clear()
                draw(GamePanel.frame)
            }
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (GamePanel.gauges == null) return false
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> touch = Touch(event.x, event.y, ViewConfiguration.get(context).scaledTouchSlop)
            MotionEvent.ACTION_MOVE -> touch?.at(event.x, event.y)
            MotionEvent.ACTION_UP -> if (touch?.at(event.x, event.y) == true) {
                val held = event.eventTime - event.downTime >= ViewConfiguration.getLongPressTimeout()
                if (pen.tap(fit.x(event.x), fit.y(event.y), held)) invalidate()
            }
        }
        return true
    }
}
