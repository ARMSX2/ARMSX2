// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Rect
import android.text.Layout
import android.text.TextPaint
import android.util.TypedValue
import android.view.Gravity
import android.view.TouchDelegate
import android.view.View
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.ceil

/**
 * The bar across the top of the second-screen panel: the [clock], the [status], the [battery] and the page [switch]. The
 * clock and the battery are null when the player has turned them off.
 *
 * The status and the switch do not make the bar any higher. They are centred on the line of the clock and may reach into
 * the bar's padding, so the tiles below are in the same place with and without them. All texts stay on one line, and the
 * status makes do with the room the others leave.
 */
@SuppressLint("ViewConstructor")
internal class PanelBar(
    context: Context, private val clock: TextView?, private val status: TextView, private val battery: TextView?,
    private val switch: TextView, private val gap: Int,
) : LinearLayout(context) {
    private val fullSize = status.textSize
    var batteryText = ""
    var statusText = ""

    init {
        gravity = Gravity.CENTER_VERTICAL
        clipToPadding = false
        status.maxLines = 1
        listOfNotNull(clock, status, battery, switch).forEach { addView(it) }
        status.layoutParams = LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
            if (clock != null) marginStart = gap
            if (battery != null) marginEnd = gap
        }
        switch.layoutParams = LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT)
            .apply { marginStart = gap }
        show(withStatus = false, withSwitch = false)
    }

    /** By themselves the clock and the battery have half of the bar each. */
    fun show(withStatus: Boolean, withSwitch: Boolean) {
        status.visibility = if (withStatus) View.VISIBLE else View.GONE
        switch.visibility = if (withSwitch) View.VISIBLE else View.GONE
        for (view in listOfNotNull(clock, battery)) {
            view.maxLines = if (withStatus) 1 else Int.MAX_VALUE
            view.layoutParams =
                if (withStatus) LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT)
                else LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }
    }

    /** Writes [batteryText] and [statusText] as they fit beside the clock and the switch. */
    fun write() {
        if (status.visibility == View.GONE) {
            battery?.write(BarText(batteryText, 1f))
            return
        }
        val across = if (width > 0) width else resources.displayMetrics.widthPixels
        var room = across - paddingLeft - paddingRight - taken(clock) - taken(switch)
        if (battery != null) {
            battery.write(BarText.fit(batteryText, room) { text, scale -> battery.widthOf(text, scale) })
            room -= taken(battery)
        }
        val margins = status.layoutParams as MarginLayoutParams
        room -= margins.marginStart + margins.marginEnd
        status.write(BarText.fit(statusText, room) { text, scale -> status.widthOf(text, scale) })
    }

    private fun TextView.write(fitted: BarText) {
        setTextSize(TypedValue.COMPLEX_UNIT_PX, fullSize * fitted.scale)
        text = fitted.text
    }

    /** The width a text needs in this view, in the letters it is shown in and with a little to spare. */
    private fun TextView.widthOf(text: CharSequence, scale: Float): Float {
        val scaled = TextPaint(paint)
        scaled.textSize = fullSize * scale
        val shown = transformationMethod?.getTransformation(text, this) ?: text
        return ceil(Layout.getDesiredWidth(shown, scaled)) + scaled.textSize / 8
    }

    private fun taken(view: TextView?): Float {
        if (view == null || view.visibility == View.GONE) return 0f
        val margins = view.layoutParams as MarginLayoutParams
        return view.widthOf(view.text, view.textSize / fullSize) + view.paddingLeft + view.paddingRight +
            margins.marginStart + margins.marginEnd
    }

    /** The height is that of the clock and the battery, as LinearLayout has it when they are alone. */
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        super.onMeasure(widthMeasureSpec, heightMeasureSpec)
        if (status.visibility == View.GONE) return
        val line = listOfNotNull(clock, battery).ifEmpty { listOf(status) }
        val height = line.maxOf { it.baseline } + line.maxOf { it.measuredHeight - it.baseline }
        setMeasuredDimension(measuredWidth, paddingTop + height + paddingBottom)
    }

    /** The switch takes touches over the whole height of the bar. */
    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)
        touchDelegate =
            if (switch.visibility == View.GONE) null
            else TouchDelegate(Rect(switch.left - gap, 0, switch.right + gap, height), switch)
    }
}
