// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.os.Handler
import android.os.Looper
import androidx.compose.ui.graphics.asComposeCanvas
import androidx.compose.ui.platform.FrameRecomposer
import androidx.compose.ui.platform.PlatformContext
import androidx.compose.ui.platform.PlatformTextInputMethodRequest
import androidx.compose.ui.platform.registerSkikoComposeImplementation
import androidx.compose.ui.scene.CanvasLayersComposeScene
import androidx.compose.ui.scene.ComposeScene
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.LayoutDirection
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.WindowImpl
import org.jetbrains.skia.PictureRecorder
import org.jetbrains.skia.Rect
import java.io.File

/** The UI thread's side of the bridge: starts the app, decides when a frame is made and when the UI is on screen. */
object LinuxUi {
    private lateinit var main: Handler
    private lateinit var context: LinuxContext
    private lateinit var recomposer: FrameRecomposer
    lateinit var scene: ComposeScene
        private set
    lateinit var activity: LinuxActivity
        private set

    private var width = 0
    private var height = 0

    // ---- Start and stop ----

    fun start(dataRoot: String, uiDir: String, w: Int, h: Int, refresh: Float, library: Boolean) {
        val t0 = System.nanoTime()
        val ui = File(uiDir)
        Fonts.use(File(ui, "fonts"), File(dataRoot, "cache/ui/fonts"))
        registerSkikoComposeImplementation()
        main = Handler(Looper.getMainLooper())
        context = LinuxContext(File(dataRoot), ui)
        android.app.Activity.application = linuxApplication(context)
        Images.start(context)
        activity = LinuxActivity.create(File(dataRoot), library)
        activity.window.keySink = android.view.Window.KeySink { LinuxInput.toPage(it) }
        android.widget.Toast.sink = android.widget.Toast.Sink { text, ms -> Toasts.show(text, ms) }
        width = w
        height = h
        measure()
        build()
        frame()
        android.util.Log.i("LinuxUi", "ready in ${(System.nanoTime() - t0) / 1_000_000} ms")
    }

    private fun build() {
        recomposer = FrameRecomposer(kotlinx.coroutines.Dispatchers.Main) { invalidated() }
        scene = CanvasLayersComposeScene(recomposer, density(), LayoutDirection.Ltr, IntSize(width, height), Platform, { invalidated() }, { invalidated() })
        scene.setContent { activity.Content() }
    }

    fun stop() {
        runCatching { com.armsx2.PlayTime.endSession() }
        context.savePreferences()
        scene.close()
        recomposer.close()
    }

    // The app is laid out for a phone held sideways: 540 units high, whatever the panel.
    private fun density() = Density((height / 540f).coerceAtLeast(0.75f))

    private fun measure() {
        val d = density().density
        context.resources.displayMetrics.apply { widthPixels = width; heightPixels = height; density = d; scaledDensity = d; densityDpi = (d * 160).toInt() }
        context.resources.configuration.apply {
            screenWidthDp = (width / d).toInt()
            screenHeightDp = (height / d).toInt()
            smallestScreenWidthDp = minOf(screenWidthDp, screenHeightDp)
            densityDpi = (d * 160).toInt()
            orientation = if (width >= height) android.content.res.Configuration.ORIENTATION_LANDSCAPE else android.content.res.Configuration.ORIENTATION_PORTRAIT
        }
        activity.configurationChanged()
    }

    fun resize(w: Int, h: Int, refresh: Float) {
        if (w <= 0 || h <= 0 || w == width && h == height) return
        width = w
        height = h
        measure()
        scene.density = density()
        scene.size = IntSize(w, h)
        frame()
    }

    private object Platform : PlatformContext.Empty() {
        override suspend fun startInputMethod(request: PlatformTextInputMethodRequest): Nothing = LinuxInput.edit(request)
    }

    // ---- Frames ----

    /** Something changed since the last frame. */
    private var dirty = false
    /** A frame is with the GPU's thread and not on screen yet. */
    private var waiting = false
    private var visible: Boolean? = null
    private var opaque = false
    private var drawing = false
    private val next = java.lang.Runnable { frame() }

    private fun invalidated() {
        if (Looper.getMainLooper().isCurrentThread) schedule() else main.post { schedule() }
    }

    private fun schedule() {
        if (dirty || drawing) { dirty = true; return }
        dirty = true
        // On screen, one frame per present; the delay is for a present that never comes. Hidden, the state still has to
        // move on (play time, a launch that ends), but no one is looking.
        if (visible == true) { if (!waiting) main.post(next) else main.postDelayed(next, 100) } else main.postDelayed(next, 200)
    }

    fun presented() {
        waiting = false
        if (dirty) { main.removeCallbacks(next); frame() }
    }

    /** A press has to be answered at once even if the UI is hidden. */
    fun inputArrived() {
        if (dirty && !waiting) { main.removeCallbacks(next); main.post(next) }
    }

    private fun frame() {
        main.removeCallbacks(next)
        dirty = false
        drawing = true
        try {
            recomposer.performFrame(System.nanoTime())
            scene.measureAndLayout()
            val show = wanted()
            val cover = covers()
            if (show) {
                PictureRecorder().use { r ->
                    scene.draw(r.beginRecording(Rect.makeWH(width.toFloat(), height.toFloat())).asComposeCanvas())
                    Picture.publish(r.finishRecordingAsPicture(), width, height)
                }
                waiting = true
            }
            if (show != visible || cover != opaque) {
                visible = show
                opaque = cover
                HostBridge.setVisible(show, cover)
            }
            if (show) HostBridge.invalidate()
        } catch (t: Throwable) {
            // Compose does not go on after a page throws. A new scene starts at the library, or over the game with the menu
            // closed, and the player can carry on.
            android.util.Log.e("LinuxUi", "a page failed, starting the UI again", t)
            Looper.onFailure?.accept(t)
            runCatching { scene.close() }
            runCatching { recomposer.close() }
            WindowImpl.inGameScreen.value = null
            build()
            dirty = true
        } finally {
            drawing = false
        }
        if (dirty) { dirty = false; schedule() }
    }

    /** Whether the UI is on screen: always without a game, and with one while the player has something of the app open. */
    fun wanted(): Boolean = (MainActivityRuntime.eState.value == EmuState.STOPPED && !hideUntilGame) || WindowImpl.frontendCovers || com.armsx2.ui.home.LibraryKeyboard.visible.value

    /** Whether nothing of the game shows. */
    private fun covers() = MainActivityRuntime.eState.value == EmuState.STOPPED || WindowImpl.inGameScreen.value != null

    /** The program was started with a game: nothing is shown until that game says it runs or the player asks for a menu. */
    var hideUntilGame = false

    // ---- Requests from the host ----

    fun openPauseMenu() {
        val running = MainActivityRuntime.eState.value
        if (running == EmuState.RUNNING || running == EmuState.PAUSED) com.armsx2.ui.InGameOverlay.toggle()
        main.removeCallbacks(next)
        frame()
    }

    fun adoptGame(path: String, serial: String, title: String) {
        hideUntilGame = false
        activity.adoptGame(path, serial, title)
    }
}
