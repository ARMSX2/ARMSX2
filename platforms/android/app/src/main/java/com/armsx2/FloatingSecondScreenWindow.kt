// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import android.annotation.SuppressLint
import android.content.ComponentCallbacks
import android.content.Context
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Outline
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.Point
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.view.GestureDetector
import android.view.Gravity
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import android.view.ViewGroup
import android.view.ViewOutlineProvider
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import androidx.compose.ui.graphics.toArgb
import com.armsx2.ui.theme.ThemeBridge
import kotlin.math.roundToInt

/**
 * System overlay window (`TYPE_APPLICATION_OVERLAY`) hosting the Second Screen panel so it can
 * float outside ARMSX2's own window over other apps, be dragged by its border, resized from the
 * bottom-right corner, and pinched to zoom.
 */
internal class FloatingSecondScreenWindow(
    context: Context,
    initialKeepAspect: Boolean,
    initialZoom: Float,
    initialContent: View,
) {
    private val appContext = context.applicationContext
    private val windowManager = appContext.getSystemService(Context.WINDOW_SERVICE) as WindowManager
    private val handler = Handler(Looper.getMainLooper())
    private val dp = appContext.resources.displayMetrics.density

    private val borderSide = (12f * dp).roundToInt()
    private val borderTop = (16f * dp).roundToInt()
    private val borderBottom = (12f * dp).roundToInt()
    private val chromeH = borderSide * 2f
    private val chromeV = (borderTop + borderBottom).toFloat()
    private val minW = 180f * dp
    private val minH = 120f * dp
    private val minVis = 48f * dp
    private val defaultMargin = 16f * dp
    private val resizeHandleSize = (28f * dp).roundToInt()

    private var keepAspect = initialKeepAspect
    private var zoom = FloatingSecondScreenGeometry.clampZoom(initialZoom)
    private var rect: FloatingRect = initialRect()

    var isShowing: Boolean = false
        private set

    private val windowParams = WindowManager.LayoutParams(
        rect.width.roundToInt(),
        rect.height.roundToInt(),
        rect.x.roundToInt(),
        rect.y.roundToInt(),
        @Suppress("DEPRECATION")
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
        else WindowManager.LayoutParams.TYPE_PHONE,
        WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
            WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS or
            WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED,
        PixelFormat.TRANSLUCENT,
    ).apply {
        gravity = Gravity.TOP or Gravity.START
    }

    private val zoomBadge: TextView
    private val hideBadgeRunnable = Runnable { zoomBadge.visibility = View.GONE }
    private val zoomContainer: ZoomContainerView
    private val frameBg = GradientDrawable().apply { cornerRadius = 14f * dp }
    private val topGripBg = GradientDrawable().apply { cornerRadius = 2f * dp }
    private val resizeHandle: ResizeHandleView
    private val root: FrameLayout

    private val configCallback = object : ComponentCallbacks {
        override fun onConfigurationChanged(newConfig: Configuration) {
            if (!isShowing) return
            val (cw, ch) = displayBounds()
            if (cw <= 0f || ch <= 0f) return
            rect = FloatingSecondScreenGeometry.fitToContainer(
                rect = rect,
                containerWidth = cw,
                containerHeight = ch,
                minWidth = minW,
                minHeight = minH,
                maxWidth = cw,
                maxHeight = ch,
                chromeHorizontal = chromeH,
                chromeVertical = chromeV,
                minVisible = minVis,
                keepAspect = keepAspect,
            )
            applyWindowLayout(persist = true)
        }

        @Deprecated("ComponentCallbacks.onLowMemory")
        override fun onLowMemory() = Unit
    }

    init {
        zoomBadge = TextView(appContext).apply {
            textSize = 12f
            setTextColor(0xFFFFFFFF.toInt())
            setPadding((8 * dp).roundToInt(), (4 * dp).roundToInt(), (8 * dp).roundToInt(), (4 * dp).roundToInt())
            background = GradientDrawable().apply {
                cornerRadius = 10f * dp
                setColor(0xBF000000.toInt())
            }
            visibility = View.GONE
        }

        zoomContainer = ZoomContainerView(appContext, initialContent)

        val topGrip = View(appContext).apply {
            background = topGripBg
        }

        resizeHandle = ResizeHandleView(appContext, 0xFF7FB2FF.toInt()).apply {
            var startRawX = 0f
            var startRawY = 0f
            var startW = 0f
            var startH = 0f
            @SuppressLint("ClickableViewAccessibility")
            setOnTouchListener { _, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        startRawX = ev.rawX
                        startRawY = ev.rawY
                        startW = rect.width
                        startH = rect.height
                        true
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val (cw, ch) = displayBounds()
                        val (nw, nh) = FloatingSecondScreenGeometry.resize(
                            startWidth = startW,
                            startHeight = startH,
                            deltaX = ev.rawX - startRawX,
                            deltaY = ev.rawY - startRawY,
                            minWidth = minW,
                            minHeight = minH,
                            maxWidth = cw,
                            maxHeight = ch,
                            chromeHorizontal = chromeH,
                            chromeVertical = chromeV,
                            keepAspect = keepAspect,
                        )
                        val (nx, ny) = FloatingSecondScreenGeometry.clampPosition(
                            x = rect.x,
                            y = rect.y,
                            width = nw,
                            height = nh,
                            containerWidth = cw,
                            containerHeight = ch,
                            minVisible = minVis,
                        )
                        rect = FloatingRect(nx, ny, nw, nh)
                        applyWindowLayout(persist = false)
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                        persistBounds()
                        true
                    }
                    else -> false
                }
            }
        }

        root = object : FrameLayout(appContext) {
            private val doubleTapDetector = GestureDetector(
                appContext,
                object : GestureDetector.SimpleOnGestureListener() {
                    override fun onDoubleTap(e: MotionEvent): Boolean {
                        setZoom(FloatingSecondScreenGeometry.DEFAULT_ZOOM)
                        SecondScreen.saveFloatingZoom(zoom)
                        showZoomBadge()
                        return true
                    }
                },
            )
            private var dragStartRawX = 0f
            private var dragStartRawY = 0f
            private var dragStartX = 0f
            private var dragStartY = 0f

            @SuppressLint("ClickableViewAccessibility")
            override fun onTouchEvent(ev: MotionEvent): Boolean {
                doubleTapDetector.onTouchEvent(ev)
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        dragStartRawX = ev.rawX
                        dragStartRawY = ev.rawY
                        dragStartX = rect.x
                        dragStartY = rect.y
                        return true
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val (cw, ch) = displayBounds()
                        val (nx, ny) = FloatingSecondScreenGeometry.clampPosition(
                            x = dragStartX + (ev.rawX - dragStartRawX),
                            y = dragStartY + (ev.rawY - dragStartRawY),
                            width = rect.width,
                            height = rect.height,
                            containerWidth = cw,
                            containerHeight = ch,
                            minVisible = minVis,
                        )
                        rect = rect.copy(x = nx, y = ny)
                        applyWindowLayout(persist = false)
                        return true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                        persistBounds()
                        return true
                    }
                }
                return super.onTouchEvent(ev)
            }
        }.apply {
            background = frameBg
            elevation = 12f * dp
            addView(
                topGrip,
                FrameLayout.LayoutParams((36f * dp).roundToInt(), (4f * dp).roundToInt()).apply {
                    gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
                    topMargin = (6f * dp).roundToInt()
                },
            )
            addView(
                zoomContainer,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT,
                ).apply {
                    setMargins(borderSide, borderTop, borderSide, borderBottom)
                },
            )
            addView(
                zoomBadge,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                ).apply {
                    gravity = Gravity.TOP or Gravity.END
                    topMargin = borderTop + (6 * dp).roundToInt()
                    marginEnd = borderSide + (6 * dp).roundToInt()
                },
            )
            addView(
                resizeHandle,
                FrameLayout.LayoutParams(resizeHandleSize, resizeHandleSize).apply {
                    gravity = Gravity.BOTTOM or Gravity.END
                },
            )
        }
        refreshChrome()
    }

    fun show() {
        if (isShowing) return
        val (cw, ch) = displayBounds()
        if (cw > 0f && ch > 0f) {
            rect = FloatingSecondScreenGeometry.fitToContainer(
                rect = rect,
                containerWidth = cw,
                containerHeight = ch,
                minWidth = minW,
                minHeight = minH,
                maxWidth = cw,
                maxHeight = ch,
                chromeHorizontal = chromeH,
                chromeVertical = chromeV,
                minVisible = minVis,
                keepAspect = keepAspect,
            )
            windowParams.x = rect.x.roundToInt()
            windowParams.y = rect.y.roundToInt()
            windowParams.width = rect.width.roundToInt()
            windowParams.height = rect.height.roundToInt()
        }
        windowManager.addView(root, windowParams)
        appContext.registerComponentCallbacks(configCallback)
        isShowing = true
        persistBounds()
    }

    fun dismiss() {
        if (!isShowing) return
        isShowing = false
        handler.removeCallbacks(hideBadgeRunnable)
        runCatching { appContext.unregisterComponentCallbacks(configCallback) }
        runCatching { windowManager.removeViewImmediate(root) }
    }

    fun setContent(view: View) {
        refreshChrome()
        zoomContainer.setContent(view)
    }

    private fun refreshChrome() {
        val scheme = ThemeBridge.scheme
        val primary = scheme?.primary?.toArgb() ?: 0xFF7FB2FF.toInt()
        val surfaceVariant = scheme?.surfaceVariant?.toArgb() ?: 0xFF1B2331.toInt()
        val onSurfaceVariant = scheme?.onSurfaceVariant?.toArgb() ?: 0xFF9AA0A6.toInt()

        frameBg.setColor((surfaceVariant and 0x00FFFFFF) or 0xEB000000.toInt())
        frameBg.setStroke((1.5f * dp).roundToInt().coerceAtLeast(1), (primary and 0x00FFFFFF) or 0xA6000000.toInt())
        topGripBg.setColor((onSurfaceVariant and 0x00FFFFFF) or 0x8C000000.toInt())
        resizeHandle.setColor(primary)
    }

    fun setKeepAspect(keep: Boolean) {
        if (keepAspect == keep) return
        keepAspect = keep
        if (!isShowing) return
        val (cw, ch) = displayBounds()
        if (cw <= 0f || ch <= 0f) return
        rect = FloatingSecondScreenGeometry.fitToContainer(
            rect = rect,
            containerWidth = cw,
            containerHeight = ch,
            minWidth = minW,
            minHeight = minH,
            maxWidth = cw,
            maxHeight = ch,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
            minVisible = minVis,
            keepAspect = keepAspect,
        )
        applyWindowLayout(persist = true)
    }

    fun setZoom(value: Float) {
        val clamped = FloatingSecondScreenGeometry.clampZoom(value)
        if (zoom == clamped) return
        zoom = clamped
        zoomContainer.applyZoom()
    }

    private fun showZoomBadge() {
        zoomBadge.text = "${(zoom * 100f).roundToInt()}%"
        zoomBadge.visibility = View.VISIBLE
        handler.removeCallbacks(hideBadgeRunnable)
        handler.postDelayed(hideBadgeRunnable, 900L)
    }

    private fun applyWindowLayout(persist: Boolean) {
        windowParams.x = rect.x.roundToInt()
        windowParams.y = rect.y.roundToInt()
        windowParams.width = rect.width.roundToInt()
        windowParams.height = rect.height.roundToInt()
        if (isShowing) {
            runCatching { windowManager.updateViewLayout(root, windowParams) }
        }
        if (persist) persistBounds()
    }

    private fun persistBounds() {
        SecondScreen.saveFloatingBounds(
            FloatingRect(
                x = rect.x / dp,
                y = rect.y / dp,
                width = rect.width / dp,
                height = rect.height / dp,
            ),
        )
    }

    private fun initialRect(): FloatingRect {
        val (cw, ch) = displayBounds()
        val saved = SecondScreen.loadFloatingBounds()?.let {
            FloatingRect(
                x = it.x * dp,
                y = it.y * dp,
                width = it.width * dp,
                height = it.height * dp,
            )
        }
        if (cw <= 0f || ch <= 0f) {
            return saved ?: FloatingRect(16f * dp, 16f * dp, 360f * dp, 240f * dp)
        }
        return if (saved == null) {
            FloatingSecondScreenGeometry.defaultRect(
                containerWidth = cw,
                containerHeight = ch,
                minWidth = minW,
                minHeight = minH,
                maxWidth = cw,
                maxHeight = ch,
                chromeHorizontal = chromeH,
                chromeVertical = chromeV,
                margin = defaultMargin,
            )
        } else {
            FloatingSecondScreenGeometry.fitToContainer(
                rect = saved,
                containerWidth = cw,
                containerHeight = ch,
                minWidth = minW,
                minHeight = minH,
                maxWidth = cw,
                maxHeight = ch,
                chromeHorizontal = chromeH,
                chromeVertical = chromeV,
                minVisible = minVis,
                keepAspect = keepAspect,
            )
        }
    }

    private fun displayBounds(): Pair<Float, Float> {
        return runCatching {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                val b = windowManager.maximumWindowMetrics.bounds
                b.width().toFloat() to b.height().toFloat()
            } else {
                val pt = Point()
                @Suppress("DEPRECATION")
                windowManager.defaultDisplay?.getRealSize(pt)
                pt.x.toFloat() to pt.y.toFloat()
            }
        }.getOrElse {
            val dm = appContext.resources.displayMetrics
            dm.widthPixels.toFloat() to dm.heightPixels.toFloat()
        }
    }

    /**
     * Clips to rounded inner corners and scales its child view around (0, 0) while measuring it
     * at `(viewportWidth / zoom, viewportHeight / zoom)` so zooming out fits more content and
     * zooming in magnifies it with accurate touch hit-testing.
     */
    private inner class ZoomContainerView(
        context: Context,
        initialChild: View,
    ) : FrameLayout(context) {
        private var contentView: View = initialChild
        private var pinching = false

        private val scaleDetector = ScaleGestureDetector(
            context,
            object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
                override fun onScale(detector: ScaleGestureDetector): Boolean {
                    val next = FloatingSecondScreenGeometry.clampZoom(zoom * detector.scaleFactor)
                    if (next != zoom) {
                        zoom = next
                        applyZoom()
                        showZoomBadge()
                    }
                    return true
                }

                override fun onScaleEnd(detector: ScaleGestureDetector) {
                    SecondScreen.saveFloatingZoom(zoom)
                }
            },
        )

        init {
            clipToOutline = true
            outlineProvider = object : ViewOutlineProvider() {
                override fun getOutline(v: View, o: Outline) {
                    o.setRoundRect(0, 0, v.width, v.height, 8f * dp)
                }
            }
            attachChild(initialChild)
        }

        fun setContent(view: View) {
            if (contentView === view) return
            removeAllViews()
            contentView = view
            attachChild(view)
        }

        fun applyZoom() {
            contentView.pivotX = 0f
            contentView.pivotY = 0f
            contentView.scaleX = zoom
            contentView.scaleY = zoom
            requestLayout()
        }

        private fun attachChild(view: View) {
            (view.parent as? ViewGroup)?.removeView(view)
            view.pivotX = 0f
            view.pivotY = 0f
            view.scaleX = zoom
            view.scaleY = zoom
            addView(view, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))
        }

        override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
            val vw = MeasureSpec.getSize(widthMeasureSpec)
            val vh = MeasureSpec.getSize(heightMeasureSpec)
            setMeasuredDimension(vw, vh)
            val (cw, ch) = FloatingSecondScreenGeometry.scaledContentSize(vw, vh, zoom)
            contentView.measure(
                MeasureSpec.makeMeasureSpec(cw, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(ch, MeasureSpec.EXACTLY),
            )
        }

        override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
            contentView.layout(0, 0, contentView.measuredWidth, contentView.measuredHeight)
        }

        override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
            scaleDetector.onTouchEvent(ev)
            val multiOrScaling = ev.pointerCount >= 2 || scaleDetector.isInProgress
            if (multiOrScaling) {
                if (!pinching) {
                    pinching = true
                    val cancel = MotionEvent.obtain(ev).apply { action = MotionEvent.ACTION_CANCEL }
                    super.dispatchTouchEvent(cancel)
                    cancel.recycle()
                }
                return true
            }
            if (pinching) {
                if (ev.actionMasked == MotionEvent.ACTION_UP || ev.actionMasked == MotionEvent.ACTION_CANCEL) {
                    pinching = false
                }
                return true
            }
            return super.dispatchTouchEvent(ev)
        }
    }

    private inner class ResizeHandleView(context: Context, color: Int) : View(context) {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            this.color = color
            strokeWidth = 2f * dp
            strokeCap = Paint.Cap.ROUND
        }

        fun setColor(color: Int) {
            if (paint.color == color) return
            paint.color = color
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            val pad = 5f * dp
            val w = width - pad * 2f
            val h = height - pad * 2f
            if (w <= 0f || h <= 0f) return
            for (step in floatArrayOf(0.35f, 0.65f, 0.95f)) {
                canvas.drawLine(
                    pad + w * (1f - step),
                    pad + h,
                    pad + w,
                    pad + h * (1f - step),
                    paint,
                )
            }
        }
    }
}
