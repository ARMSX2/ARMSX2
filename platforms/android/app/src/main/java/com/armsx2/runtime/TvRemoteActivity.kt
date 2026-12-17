package com.armsx2.runtime

import android.app.Activity
import android.graphics.Color
import android.os.Bundle
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.WindowManager
import android.widget.LinearLayout
import android.widget.TextView

/**
 * The handheld's screen while ARMSX2 runs on a TV.
 *
 * Android sends controller input to the screen that was used last. With ARMSX2 alone on the TV, a
 * touch on the handheld would hand that screen to the launcher, and the pads would go with it. So
 * the handheld shows this instead, and every key and stick movement it gets goes straight on to
 * ARMSX2 on the TV: the pads reach ARMSX2 whichever screen Android picks.
 */
class TvRemoteActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        current = this
        // Focusable on purpose: an activity with no focusable window makes Android wait on it for
        // input until it reports the app as not responding. The keys it gets go on to the TV.
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        // The TV is drawn on the handheld panel's clock, so the panel runs at the TV's 60 Hz while
        // this is up: at 120 Hz the two drift apart and the TV judders.
        runCatching {
            val tvHz = TvMode.tvRefreshRate(this@TvRemoteActivity)
            val modes = display?.supportedModes ?: emptyArray()
            val cur = display?.mode
            modes.filter { cur == null || (it.physicalWidth == cur.physicalWidth && it.physicalHeight == cur.physicalHeight) }
                .minByOrNull { kotlin.math.abs(it.refreshRate - tvHz) }
                ?.let { m -> window.attributes = window.attributes.also { it.preferredDisplayModeId = m.modeId } }
        }
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setBackgroundColor(Color.BLACK)
        }
        root.addView(TextView(this).apply {
            text = com.armsx2.i18n.I18n.get("tvmode.onTv")
            setTextColor(Color.WHITE)
            textSize = 22f
            gravity = Gravity.CENTER
        })
        root.addView(TextView(this).apply {
            text = com.armsx2.i18n.I18n.get("tvmode.onTv.desc")
            setTextColor(Color.argb(170, 255, 255, 255))
            textSize = 15f
            gravity = Gravity.CENTER
            setPadding(48, 24, 48, 0)
        })
        setContentView(root)
    }

    override fun onDestroy() {
        if (current === this) current = null
        super.onDestroy()
    }

    // Android only redraws menus for keys reaching a focused view; the TV window never has window
    // focus (this one does), so its content view is focused by hand before the key goes on.
    private fun focusTv(main: MainActivityRuntime) {
        runCatching {
            val decor = main.window.decorView
            if (decor.findFocus() == null) {
                val content = decor.findViewById<android.view.ViewGroup>(android.R.id.content)
                val v = content?.getChildAt(0) ?: content ?: decor
                v.isFocusable = true
                v.isFocusableInTouchMode = true
                v.requestFocus()
            }
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val main = MainActivityRuntime.instance ?: return super.dispatchKeyEvent(event)
        focusTv(main)
        return main.dispatchKeyEvent(event) || event.keyCode == KeyEvent.KEYCODE_BUTTON_MODE
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
        MainActivityRuntime.instance?.dispatchGenericMotionEvent(event) ?: super.dispatchGenericMotionEvent(event)

    companion object {
        @Volatile var current: TvRemoteActivity? = null
    }
}
