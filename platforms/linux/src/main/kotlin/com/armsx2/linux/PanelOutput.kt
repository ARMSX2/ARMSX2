// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.graphics.Bitmap
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import com.armsx2.gamepanel.*
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settings.ToggleRow
import com.armsx2.ui.settingshub.SettingsCategoryNav
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

/** The window thread never waits for Compose. Only the UI thread touches the gauges and their images. */
internal object PanelOutput {
    private const val KEY = "secondScreen.enabled"
    private const val WIDTH = 1280
    private const val HEIGHT = 800
    private val enabled by lazy { mutableStateOf(MainActivityRuntime.prefs.getBoolean(KEY, false)) }
    private val empty = IntArray(0)
    private val ready = AtomicReference<IntArray?>()
    private val pending = AtomicBoolean()
    private var drawing: PanelDrawing? = null
    private var bitmap: Bitmap? = null
    private var revision = -1

    private val setting: @Composable () -> Unit = {
        ToggleRow(str("secondScreen.label"), enabled.value) {
            enabled.value = it
            MainActivityRuntime.prefs.edit().putBoolean(KEY, it).apply()
        }
    }

    /** null keeps the last picture, zero length closes the window. Disconnect always follows pending work. */
    fun exchange(present: Boolean, x: Float, y: Float, held: Boolean): IntArray? {
        val result = ready.getAndSet(null)
        if (!present || x >= 0 || pending.compareAndSet(false, true)) HostBridge.post {
            try {
                SettingsCategoryNav.hostSecondScreen = if (present) setting else null
                if (!present || !enabled.value) {
                    clear()
                } else {
                    if (x >= 0 && drawing?.tap(x, y, held) == true) revision = -1
                    sample()
                }
            } catch (e: Throwable) {
                android.util.Log.e("PanelOutput", "Could not draw the second screen", e)
                clear()
            } finally {
                pending.set(false)
            }
        }
        return if (present) result else empty
    }

    private fun clear() {
        if (drawing != null) GamePanel.forget()
        drawing = null
        bitmap?.recycle()
        bitmap = null
        revision = -1
        ready.set(empty)
    }

    private fun sample() {
        if (drawing == null) {
            GamePanel.loadPreferences()
            drawing = PanelDrawing()
        }
        GamePanel.poll()
        val gauges = selected(GamePanel.gauges, GamePanel.page())
        if (gauges == null) {
            ready.set(empty)
            revision = -1
            return
        }
        if (revision == GamePanel.revision) return
        val target = bitmap ?: Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888).also { bitmap = it }
        val frame = GamePanel.frame
        org.jetbrains.skia.Canvas(target.skia).use {
            drawing!!.draw(it, WIDTH, HEIGHT, gauges, frame, GamePanel.pictures)
        }
        val pixels = IntArray(3 + WIDTH * HEIGHT)
        pixels[0] = frame[Field.Generation]
        pixels[1] = frame[Field.Scene]
        pixels[2] = gauges.draws(GamePanel.pictures).sumOf { 1 shl it.ordinal }
        target.getPixels(pixels, 3, WIDTH, 0, 0, WIDTH, HEIGHT)
        ready.set(pixels)
        revision = GamePanel.revision
    }

    internal fun selected(gauges: GameGauges?, page: GamePanelPage) =
        gauges?.takeIf { page == GamePanelPage.Gauges }
}
