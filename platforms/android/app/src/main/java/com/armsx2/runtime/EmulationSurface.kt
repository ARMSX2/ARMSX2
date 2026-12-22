package com.armsx2.runtime

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.hardware.display.DisplayManager
import android.os.Build
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.Window
import android.view.WindowManager
import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import kr.co.iefriends.pcsx2.NativeApp

class EmulationSurface(context: Context, private val isTv: Boolean = false) :
    SurfaceView(context),
    SurfaceHolder.Callback,
    DisplayManager.DisplayListener {
    private var viewWidth = 0
    private var viewHeight = 0

    // Auto-tune's trial of the hw scaler (AutoTuneStore.onDisplayScale): the step to use in place of the saved
    // setting, -1 for none. Written from the core's thread, read on the UI thread.
    @Volatile private var autoTuneScaler = -1
    private var gameActive = false
    private val frameRateVote = RefreshRateVote { hz ->
        val accepted = if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || !holder.surface.isValid) {
            false
        } else {
            runCatching {
                holder.surface.setFrameRate(
                    hz,
                    Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,
                    Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS,
                )
            }.isSuccess
        }
        runCatching { NativeApp.notePanelVote(hz, accepted) }
        accepted
    }
    private val displayManager =
        context.getSystemService(Context.DISPLAY_SERVICE) as DisplayManager
    private val frameRateMonitor = object : Runnable {
        private var looks = 0
        private var lock = false

        override fun run() {
            if (!gameActive || !isAttachedToWindow) return
            // Every look for the panel lock's answer, one atomic read; every fifth for the rest.
            val answer = NativeApp.panelLockWantsMode()
            if (looks % 5 == 0 || answer != lock) {
                lock = answer
                applyFrameRatePreference()
                // Android need not call back for a mode change our own request made.
                if (mayDeliver()) reportActualDisplayRefreshRate()
            }
            // The VM's nominal rate becomes available after the Surface: poll quickly until it does. Keep this
            // cheap poll alive so PAL/NTSC changes and disc swaps are picked up too.
            val known = NativeApp.getNominalFrameRate() > 0f
            looks = if (known) looks + 1 else 0
            postDelayed(this, if (known) FRAME_RATE_MONITOR_MS else FRAME_RATE_RETRY_MS)
        }
    }

    init {
        if (!isTv) handheld = this
        holder.addCallback(this)
        isFocusable = true
        isFocusableInTouchMode = true
        defaultFocusHighlightEnabled = false
        keepScreenOn = true
    }

    private fun hostWindow(): Window? {
        // TV mode's surface lives in a Presentation on the TV: the activity's window belongs to the
        // handheld, and a display mode asked for there would be the handheld's.
        if (isTv) return null
        var current: Context? = context
        while (current is ContextWrapper) {
            if (current is Activity) return current.window
            current = current.baseContext
        }
        return null
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        hostWindow()?.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        displayManager.registerDisplayListener(this, null)
        if (gameActive) {
            removeCallbacks(frameRateMonitor)
            post(frameRateMonitor)
        }
    }

    override fun onDetachedFromWindow() {
        removeCallbacks(frameRateMonitor)
        frameRateVote.clear()
        displayManager.unregisterDisplayListener(this)
        hostWindow()?.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        super.onDetachedFromWindow()
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        // The TV's window never takes focus: the controllers stay with the handheld's.
        if (!isTv) requestFocus()
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (!mayDeliver()) return
        delivered = this
        reportActualDisplayRefreshRate()
        applyFrameRatePreference()
        pushDisplayCutoutInset(width, height)
        pushCameraRotation()
        NativeApp.onNativeSurfaceChanged(holder.surface, width, height)
    }

    /**
     * Tell the EyeToy's camera how the screen is turned (cam-android.cpp). A camera built into the
     * device turns with it, so its picture is turned back by this. Sent from here on creation and
     * every rotation, and from onDisplayChanged for the half turn between the two landscapes,
     * which changes no size.
     */
    private fun pushCameraRotation() {
        val degrees = when (runCatching { display?.rotation }.getOrNull()) {
            Surface.ROTATION_90 -> 90
            Surface.ROTATION_180 -> 180
            Surface.ROTATION_270 -> 270
            else -> 0
        }
        runCatching { NativeApp.setCameraDisplayRotation(degrees) }
    }

    /**
     * Tell the GS how much room a punch-hole/notch camera needs at the top.
     *
     * Portrait top-aligns the render so the bottom is free for touch controls, which put the image
     * directly under the camera — it sat on the game, reported by Isshin. Sent from here because
     * this is the one place that runs on creation AND on every rotation and resize, and the value
     * has to be in the same surface pixels the renderer works in.
     *
     * Landscape sends 0: the cutout is then on a side, and shifting vertically would not help.
     */
    private fun pushDisplayCutoutInset(width: Int, height: Int) {
        val inset = if (height > width && Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            runCatching { rootWindowInsets?.displayCutout?.safeInsetTop ?: 0 }.getOrDefault(0)
        } else {
            0
        }
        runCatching { NativeApp.setPortraitRenderTopInset(inset) }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        frameRateVote.surfaceDestroyed()
        // ★ onNativeSurfaceDestroyed(), NOT onNativeSurfaceChanged(null, 0, 0). Both null s_window,
        // but the latter gates its MTGS::UpdateDisplayWindow() repost on `width > 0 && height > 0`
        // — false here — so the GS thread was NEVER told the surface died. It could then sit in
        // vkAcquireNextImageKHR with a UINT64_MAX timeout on a swapchain whose window is no longer
        // composited, and because every Java->GS route is marshalled through the CPU thread, the
        // only code that could rebuild the swapchain was queued behind the CPU thread that the GS
        // thread was blocking. Nothing times out — that is the "sometimes it never unpauses" case.
        // The correct entry point existed and was fully implemented; it just had no caller.
        // Only the surface the emulator holds: in TV mode the handheld's window can go away (the
        // app reopened on the TV) while the emulator draws on the TV's, and the other way round.
        if (delivered !== this) return
        delivered = null
        NativeApp.onNativeSurfaceDestroyed()
    }

    /** In TV mode only the TV's surface talks to the emulator; otherwise only the handheld's. */
    private fun mayDeliver(): Boolean = owner?.let { it === this } ?: !isTv

    /** Hands the emulator this surface again, as it is now (TV mode giving the game back). */
    fun redeliverSurface() {
        // post(): straight after a window change the view may not be laid out yet, and a 0x0
        // report is what the native side is told to ignore.
        post {
            if (!mayDeliver()) return@post
            val current = holder.surface
            if (current != null && current.isValid && width > 0 && height > 0) {
                // The SURFACE's size, as surfaceChanged reports it, not the view's: a resolution
                // override pins the buffer smaller than the view.
                val frame = holder.surfaceFrame
                val w = if (frame.width() > 0) frame.width() else width
                val h = if (frame.height() > 0) frame.height() else height
                delivered = this
                reportActualDisplayRefreshRate()
                NativeApp.onNativeSurfaceChanged(current, w, h)
            }
        }
    }

    private fun hostActivity(): Activity? {
        var current: Context? = context
        while (current is ContextWrapper) {
            if (current is Activity) return current
            current = current.baseContext
        }
        return null
    }

    override fun onDisplayAdded(displayId: Int) {
        if (!isTv) hostActivity()?.let { TvMode.refresh(it) }
    }

    override fun onDisplayRemoved(displayId: Int) {
        if (!isTv) hostActivity()?.let { TvMode.refresh(it) }
    }

    override fun onDisplayChanged(displayId: Int) {
        if (displayId != display?.displayId || !mayDeliver()) return
        reportActualDisplayRefreshRate()
        pushCameraRotation()
    }

    /**
     * Withdraw the surface request when the game stops. A pause keeps it, so the panel does not change, except a request
     * for the lock's own rate: the menus get the panel's usual rate back.
     */
    fun setGameActive(active: Boolean) {
        if (!isTv) {
            hostActivity()?.let { TvMode.refresh(it, active) }
            AynClocks.onGameRunning(active)
        }
        if (gameActive == active) {
            if (active) applyFrameRatePreference()
            return
        }
        gameActive = active
        removeCallbacks(frameRateMonitor)
        if (active) {
            applyFrameRatePreference()
            postDelayed(frameRateMonitor, FRAME_RATE_RETRY_MS)
        } else if (MainActivityRuntime.eState.value != EmuState.PAUSED || frameRateVote.followsLock) {
            frameRateVote.clear()
        }
    }

    fun applyFrameRatePreference() {
        // Android 12 exposes both the seamless alternatives and the seamless-only request.
        // A surface callback can arrive before the activity processes a VM state change.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || !isAttachedToWindow || !holder.surface.isValid) {
            frameRateVote.clear()
            return
        }
        if (!gameActive || MainActivityRuntime.eState.value != EmuState.RUNNING) {
            if (MainActivityRuntime.eState.value != EmuState.PAUSED || frameRateVote.followsLock) frameRateVote.clear()
            return
        }

        runCatching {
            val screen = display ?: return frameRateVote.clear()
            val guestHz = NativeApp.getNominalFrameRate()
            val lock = NativeApp.panelLockWantsMode()
            if (!canVoteForRefreshRate(guestHz, lock)) return frameRateVote.clear()
            val current = screen.mode
            // The nominal field clock changes with the guest video signal. Neither rendered
            // FPS nor the refresh rate we asked for tells us the actual display cadence.
            frameRateVote.update(
                guestHz,
                lock,
                screen.displayId,
                RefreshRateVote.Mode(current.physicalWidth, current.physicalHeight, current.refreshRate),
                current.alternativeRefreshRates,
                screen.supportedModes.map {
                    RefreshRateVote.Mode(it.physicalWidth, it.physicalHeight, it.refreshRate)
                },
            )
        }.onFailure { frameRateVote.clear() }
    }

    private fun canVoteForRefreshRate(guestHz: Float, lock: Boolean): Boolean {
        // Respect the display-mode hotkey and any explicit window rate.
        val attrs = hostWindow()?.attributes ?: return false
        // Fast-forward and slow motion keep a request for the lock's own rate: no mode change on speed.
        if (attrs.preferredDisplayModeId != 0 || attrs.preferredRefreshRate > 0f ||
            (MainActivityRuntime.hasSpeedOverride() && !lock) ||
            !NativeApp.isHardwareRenderer()
        ) return false

        val settingsKey = MainActivityRuntime.currentGame.value?.settingsKey
            ?: NativeApp.getGameSerial().takeIf { it.isNotBlank() }
        return RefreshRateVote.settingsAllow(ConfigStore.resolveForGame(settingsKey), guestHz)
    }

    private fun reportActualDisplayRefreshRate() {
        NativeApp.setDisplayRefreshRate(currentDisplayRefreshHz())
    }

    override fun onSizeChanged(width: Int, height: Int, oldWidth: Int, oldHeight: Int) {
        super.onSizeChanged(width, height, oldWidth, oldHeight)
        viewWidth = width
        viewHeight = height
        applyOutputScale()
    }

    /**
     * Auto-tune tries a hw scaler step: [value] >= 0 is used in place of the saved setting until it is set to -1,
     * which goes back to the saved one. Any thread; the surface is resized on the UI thread.
     */
    fun setAutoTuneScaler(value: Int) {
        autoTuneScaler = value
        post { applyOutputScale() }
    }

    fun applyOutputScale() {
        if (viewWidth <= 0 || viewHeight <= 0) return
        // Scoped, not a raw pref: both of these are per-game overridable, so resolve the
        // effective Settings for whatever is running. Reading prefs here would ignore a
        // per-game value (and writing them there was the bug that made a Game-scope
        // change also move Global).
        //
        // Resolved from ConfigStore rather than InGameOverlay.settingsState on purpose:
        // that state is only populated when the overlay OPENS, so at game-boot layout it
        // still holds the previous game's (or global) values and the new game's override
        // would not apply until you opened the menu.
        val effective = runCatching {
            com.armsx2.config.ConfigStore.resolveForGame(MainActivityRuntime.currentGame.value?.settingsKey)
        }.getOrElse { com.armsx2.ui.InGameOverlay.settingsState.value }
        val multiplier = if (autoTuneScaler >= 0) autoTuneScaler else effective.output.hwScaler

        // Base output resolution: an explicit "WxH" override when set (fixes wrong panel detection,
        // e.g. a 1920x1080 panel mis-reported as 1920x1200 which squishes 16:9 games — issue #398),
        // otherwise the SurfaceView's laid-out size. The override is a landscape size; on a screen
        // held upright it sets only the resolution: the view's own shape, at the override's short
        // side.
        val override = parseResOverride(effective.output.screenResOverride)
        val (baseW, baseH) = when {
            override == null -> viewWidth to viewHeight
            viewHeight <= viewWidth -> override
            else -> {
                val short = minOf(override.first, override.second)
                short to (short.toLong() * viewHeight / viewWidth).toInt()
            }
        }

        // Auto-tune reads the setting in effect and the size it shrinks from to decide whether lowering it would
        // change anything (the display resolution lever).
        NativeApp.setOutputScaleState(multiplier, minOf(baseW, baseH))

        // hwScaler (if > 0) downscales the short side to 448*multiplier for weak GPUs, applied to
        // whatever base we picked above.
        val shortSide = minOf(baseW, baseH)
        val targetShortSide = if (multiplier > 0) 448 * multiplier else shortSide
        val scale = if (targetShortSide in 1 until shortSide) targetShortSide.toFloat() / shortSide else 1f

        // With no override and no downscale, let the surface track the layout (native panel size) —
        // the original behavior. Otherwise pin an explicit buffer size and let the compositor scale.
        if (override == null && scale == 1f) {
            holder.setSizeFromLayout()
            return
        }
        holder.setFixedSize(
            (baseW * scale).toInt().coerceAtLeast(1),
            (baseH * scale).toInt().coerceAtLeast(1),
        )
    }

    /** Parse a "WIDTHxHEIGHT" override pref (e.g. "1920x1080") to a size, or null for "auto"/unset/bad. */
    private fun parseResOverride(value: String?): Pair<Int, Int>? {
        if (value.isNullOrBlank() || value == "auto") return null
        val m = Regex("^\\s*(\\d{2,5})\\s*[xX]\\s*(\\d{2,5})\\s*$").find(value) ?: return null
        val w = m.groupValues[1].toIntOrNull() ?: return null
        val h = m.groupValues[2].toIntOrNull() ?: return null
        return if (w in 64..8192 && h in 64..8192) Pair(w, h) else null
    }

    private fun currentDisplayRefreshHz(): Float =
        runCatching { display?.refreshRate ?: 0f }.getOrDefault(0f)

    companion object {
        /** TV mode's surface while the game is drawn on the TV from the handheld; null otherwise. */
        @Volatile var owner: EmulationSurface? = null

        /** The activity's own game surface. */
        @Volatile var handheld: EmulationSurface? = null

        /** The surface the emulator was last handed, so only that one reports going away. */
        @Volatile private var delivered: EmulationSurface? = null

        private const val FRAME_RATE_RETRY_MS = 500L
        private const val FRAME_RATE_MONITOR_MS = 1_000L
    }
}
