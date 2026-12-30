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

    fun start(dataRoot: String, uiDir: String, w: Int, h: Int, refresh: Float, library: Boolean, resumeState: String) {
        val t0 = System.nanoTime()
        val ui = File(uiDir)
        val base = SettingsSync.readBase(File(dataRoot))
        Fonts.use(File(ui, "fonts"), File(SettingsSync.uiCache, "fonts"))
        registerSkikoComposeImplementation()
        main = Handler(Looper.getMainLooper())
        context = LinuxContext(File(dataRoot), ui)
        android.app.Activity.application = linuxApplication(context)
        Images.start()
        activity = LinuxActivity.create(base, library)
        if (resumeState.isNotEmpty()) activity.resumeFile.value = File(resumeState)
        activity.window.keySink = android.view.Window.KeySink { LinuxInput.toPage(it) }
        android.widget.Toast.sink = android.widget.Toast.Sink { text, ms -> Toasts.show(text, ms) }
        width = w
        height = h
        if (refresh > 1) period = (1000 / refresh).toInt()
        measure()
        build()
        frame()
        android.util.Log.i("LinuxUi", "ready in ${(System.nanoTime() - t0) / 1_000_000} ms")
    }

    private fun build() {
        // An effect of a page that throws ends the recomposer without a word to the frame loop.
        val failed = kotlinx.coroutines.CoroutineExceptionHandler { _, t -> main.post { rebuild(t) } }
        recomposer = FrameRecomposer(kotlinx.coroutines.Dispatchers.Main + failed) { invalidated() }
        scene = CanvasLayersComposeScene(recomposer, density(), LayoutDirection.Ltr, IntSize(width, height), Platform, { changed() }, { changed() })
        scene.setContent {
            LinuxInput.focus = androidx.compose.ui.platform.LocalFocusManager.current
            // Compose would ask Swing for a browser. There is none, so the player gets the address to read.
            val links = object : androidx.compose.ui.platform.UriHandler { override fun openUri(uri: String) = Toasts.show(uri, 5000) }
            androidx.compose.runtime.CompositionLocalProvider(androidx.compose.ui.platform.LocalUriHandler provides links) { activity.Content() }
        }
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
        if (refresh > 1) period = (1000 / refresh).toInt()
        if (w <= 0 || h <= 0 || w == width && h == height) return
        width = w
        height = h
        measure()
        scene.density = density()
        scene.size = IntSize(w, h)
        stale = true
        frame()
    }

    private object Platform : PlatformContext.Empty() {
        override suspend fun startInputMethod(request: PlatformTextInputMethodRequest): Nothing = LinuxInput.edit(request)
    }

    // ---- Frames ----

    /** Compose wants to run: something changed, or an animation waits for the time to move on. */
    private var dirty = false
    /** What is on screen is out of date. An animation that changes nothing visible does not set it, and costs no drawing. */
    private var stale = true
    /** A frame is with the GPU's thread and not on screen yet. */
    private var waiting = false
    private var visible: Boolean? = null
    private var opaque = false
    private var running = false
    private var last = 0L
    private var period = 16
    private val next = java.lang.Runnable { frame() }

    private fun changed() { stale = true; invalidated() }
    private fun invalidated() {
        if (Looper.getMainLooper().isCurrentThread) schedule() else main.post { schedule() }
    }

    private fun schedule() {
        if (dirty || running) { dirty = true; return }
        dirty = true
        val since = (System.nanoTime() - last) / 1_000_000
        main.postDelayed(next, when {
            // Hidden, the state still has to move on (play time, a launch that ends), but no one is looking.
            visible != true -> 200
            // One frame per present; this is for a present that never comes.
            waiting -> 100
            else -> (period - since).coerceAtLeast(0)
        })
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
        running = true
        last = System.nanoTime()
        try {
            recomposer.performFrame(last)
            scene.measureAndLayout()
            val show = wanted()
            val cover = covers()
            val draw = show && (stale || visible != true)
            if (draw) {
                stale = false
                PictureRecorder().use { r ->
                    val canvas = r.beginRecording(Rect.makeWH(width.toFloat(), height.toFloat()))
                    scene.draw(canvas.asComposeCanvas())
                    LinuxInput.setupFocus()?.let { ring(canvas, it) }
                    Picture.publish(r.finishRecordingAsPicture(), width, height)
                }
                waiting = true
            }
            if (show && visible != true) LinuxInput.readSettings()
            if (show != visible || cover != opaque) {
                visible = show
                opaque = cover
                HostBridge.setVisible(show, cover)
            }
            if (draw) HostBridge.invalidate()
        } catch (t: Throwable) {
            rebuild(t)
        } finally {
            running = false
        }
        if (dirty) { dirty = false; schedule() }
    }

    /** The ring the app draws around the control a controller has selected, for the pages that draw none. */
    private fun ring(canvas: org.jetbrains.skia.Canvas, at: androidx.compose.ui.geometry.Rect) = org.jetbrains.skia.Paint().use { p ->
        val d = density().density
        p.mode = org.jetbrains.skia.PaintMode.STROKE
        p.strokeWidth = 2.5f * d
        p.color = 0xFF3DA5FF.toInt()
        p.isAntiAlias = true
        canvas.drawRRect(org.jetbrains.skia.RRect.makeLTRB(at.left - 2 * d, at.top - 2 * d, at.right + 2 * d, at.bottom + 2 * d, 15 * d), p)
    }

    private var rebuilt = 0L

    /** Compose does not go on after a page throws. A new scene starts at the library, or over the game with the full pages
     *  closed, and the player can carry on. */
    private fun rebuild(t: Throwable) {
        android.util.Log.e("LinuxUi", "a page failed, starting the UI again", t)
        Looper.onFailure?.accept(t)
        // One failure can be reported twice.
        val now = System.nanoTime()
        if (now - rebuilt < 500_000_000L) return
        rebuilt = now
        runCatching { scene.close() }
        runCatching { recomposer.close() }
        WindowImpl.inGameScreen.value = null
        com.armsx2.navigation.UiNavigator.home()
        build()
        stale = true
        invalidated()
    }

    /** Whether the UI is on screen: always without a game, and with one while the player has something of the app open. */
    fun wanted(): Boolean = (MainActivityRuntime.eState.value == EmuState.STOPPED && !hideUntilGame) || WindowImpl.frontendCovers || com.armsx2.ui.home.LibraryKeyboard.visible.value

    /** Whether nothing of the game shows. */
    private fun covers() = MainActivityRuntime.eState.value == EmuState.STOPPED || WindowImpl.inGameScreen.value != null

    /** The program was started with a game: nothing is shown until that game says it runs or the player asks for a menu. */
    var hideUntilGame = false

    // ---- Requests from the host ----

    fun saveStateAndExit() {
        val state = MainActivityRuntime.eState.value
        if (state == EmuState.RUNNING || state == EmuState.PAUSED) MainActivityRuntime.closeGame(saveAutosave = true)
    }

    fun resumeFailed() {
        hideUntilGame = false
        activity.resumeFailed.value = true
        frame()
    }

    fun openPauseMenu() {
        val running = MainActivityRuntime.eState.value
        if (running == EmuState.RUNNING || running == EmuState.PAUSED) com.armsx2.ui.InGameOverlay.toggle()
        main.removeCallbacks(next)
        frame()
    }

    fun adoptGame(path: String, serial: String, title: String, externalLauncher: Boolean) {
        hideUntilGame = false
        activity.adoptGame(path, serial, title, externalLauncher)
    }
}
