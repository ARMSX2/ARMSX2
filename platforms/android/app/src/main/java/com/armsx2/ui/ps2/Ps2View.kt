package com.armsx2.ui.ps2

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.SurfaceTexture
import android.media.AudioTrack
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES30
import android.util.Log
import android.view.Choreographer
import android.view.MotionEvent
import android.view.TextureView
import java.io.File
import java.util.concurrent.locks.LockSupport
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * PS2 Mode's screen: the console's boot, then its main menu, drawn on its own GL thread from the
 * user's BIOS. The scenes follow the BIOS's own draws (captured from the real BIOS running in
 * ARMSX2): the boot flies through six fog planes (TEXOFOG4/2/1, added at GS FIX 20) past glass
 * cubes and drifting lights, with ARMSX2 where the BIOS shows its maker; the menu is the ring of
 * orbs with their trails, softened, under the BIOS font.
 */
@SuppressLint("ViewConstructor")
class Ps2View(
    context: Context,
    private val biosFile: File?,
    private val onExit: () -> Unit,
    private val onClose: () -> Unit,
    private val onOpen: (Int, Boolean) -> Unit,
    /** The BIOS could not be read as a PS2 menu (the scene could not be made from it). */
    private val onUnreadable: () -> Unit = {},
) :
    TextureView(context), TextureView.SurfaceTextureListener {
    private var thread: RenderThread? = null

    /**
     * What outlives the GL thread and the view itself, for one PS2 Mode session: Android can take the
     * view's surface away and give it back (memory running low behind an opaque screen, the app in
     * the background), and a game run from the Browser takes the whole view down; either way the
     * scene goes on from where it was, same clock, same orbs, never its boot again. Entering PS2
     * Mode again ([Ps2Mode.bootCount]) is the console switched on: the boot plays.
     */
    private object Kept {
        private var session = -1
        @Volatile var clock = 0.0
        @Volatile var selection = 0

        fun begin(session: Int) {
            if (this.session == session) return
            this.session = session
            clock = 0.0
            selection = 0
        }
    }

    private var keptClock: Double
        get() = Kept.clock
        set(v) { Kept.clock = v }
    private var keptSelection: Int
        get() = Kept.selection
        set(v) { Kept.selection = v }

    init {
        Kept.begin(Ps2Mode.bootCount.intValue)
        surfaceTextureListener = this
        isOpaque = true
    }

    override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) {
        thread = RenderThread(st, w, h).also { it.paused = windowVisibility != VISIBLE; it.start() }
        vsyncOn(windowVisibility == VISIBLE)
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        thread?.paused = visibility != VISIBLE
        vsyncOn(visibility == VISIBLE && thread != null)
    }

    override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) { thread?.resize(w, h) }

    override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
        vsyncOn(false)
        thread?.finish(); thread = null
        return true
    }

    override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}

    /**
     * The display's beat, passed to the GL thread: it draws on it, so every frame stays on screen
     * for the same time (an evenly paced 60 on a 120 Hz panel, rather than frames held for one
     * refresh or three as a timer drifts against it).
     */
    private val beat = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!beating) return
            thread?.vsync(frameTimeNanos)
            Choreographer.getInstance().postFrameCallback(this)
        }
    }
    private var beating = false

    private fun vsyncOn(on: Boolean) {
        if (on == beating) return
        beating = on
        if (on) Choreographer.getInstance().postFrameCallback(beat) else Choreographer.getInstance().removeFrameCallback(beat)
    }

    private var downY = 0f
    private var dragDone = 0f
    private var dragging = false

    /**
     * Touch, in frame coordinates (640x448), as XMB Mode takes it: a drag steps the selection a row
     * per [DRAG_STEP] (finger up moves down the list), and a touch that didn't drag is a tap.
     */
    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val (fx, fy) = toFrame(e.x, e.y)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { downY = fy; dragDone = 0f; dragging = false }
            MotionEvent.ACTION_MOVE -> {
                if (!dragging && kotlin.math.abs(fy - downY) > TOUCH_SLOP) dragging = true
                if (dragging) {
                    while (fy - downY - dragDone <= -DRAG_STEP) { Ps2Input.press(Ps2Button.DOWN); dragDone -= DRAG_STEP }
                    while (fy - downY - dragDone >= DRAG_STEP) { Ps2Input.press(Ps2Button.UP); dragDone += DRAG_STEP }
                }
            }
            MotionEvent.ACTION_UP -> if (!dragging) thread?.tap(fx, fy)
        }
        return true
    }

    private fun toFrame(x: Float, y: Float): Pair<Float, Float> {
        val (vx, vy, vw, vh) = letterbox(width, height)
        // GL's viewport origin is bottom left; the view's is top left.
        val top = height - (vy + vh)
        val fw = Ps2Gl.frameWidth(vw, vh)
        val fh = if (Ps2Aspect.full) Ps2Gl.frameHeight(vw, vh) else 448f
        return Pair((640f - fw) / 2f + (x - vx) / vw * fw, (448f - fh) / 2f + (y - top) / vh * fh)
    }

    private inner class RenderThread(private val st: SurfaceTexture, @Volatile private var w: Int, @Volatile private var h: Int) : Thread("ps2-gl") {
        @Volatile private var running = true
        @Volatile var paused = false
            set(v) { field = v; LockSupport.unpark(this) }
        private val taps = java.util.concurrent.ConcurrentLinkedQueue<Pair<Float, Float>>()

        private var display: EGLDisplay = EGL14.EGL_NO_DISPLAY
        private var ctx: EGLContext = EGL14.EGL_NO_CONTEXT
        private var surface: EGLSurface = EGL14.EGL_NO_SURFACE

        private val gl = Ps2Gl()
        private var scene: Ps2Scene? = null

        fun resize(nw: Int, nh: Int) { w = nw; h = nh }
        fun finish() { running = false; LockSupport.unpark(this); runCatching { join(500) } }
        fun tap(x: Float, y: Float) { taps.add(Pair(x, y)) }

        @Volatile private var beats = 0L
        @Volatile private var beatPeriod = 16_666_667L
        private var lastBeat = 0L
        private var drawnBeat = 0L

        /** A refresh of the display ([ns] its time): the GL thread may draw. */
        fun vsync(ns: Long) {
            val d = ns - lastBeat
            if (lastBeat != 0L && d in 4_000_000L..40_000_000L) beatPeriod = (beatPeriod * 7 + d) / 8
            lastBeat = ns
            beats++
            LockSupport.unpark(this)
        }

        /** When the next frame is due, from the beats so far; 0 before the first. */
        private var nextAt = 0L

        /**
         * Waits for the refresh to draw on: every one up to 60 a second, every other at 120 or 144.
         * A beat the main thread is late passing on (it is busy) is drawn on when it was due, so
         * the scene keeps its pace whatever the menus over it are doing.
         */
        private fun waitBeat() {
            val every = max(1L, FRAME_NS / beatPeriod)
            while (running && !paused) {
                val n = beats
                val now = System.nanoTime()
                if (n - drawnBeat >= every) {
                    drawnBeat = n
                    nextAt = lastBeat + every * beatPeriod
                    return
                }
                val due = if (nextAt > 0L) nextAt + 2_000_000L else now + 50_000_000L
                if (now >= due) {
                    drawnBeat = n
                    nextAt = max(nextAt + every * beatPeriod, now + beatPeriod)
                    return
                }
                LockSupport.parkNanos(this, due - now)
            }
        }

        /**
         * The scene's resolution, as a multiple of the console's: as sharp as the screen can show
         * to begin with (three times on a 1080p screen, as an emulator upscales the BIOS), then a
         * step down at a time while frames run late, so a slower GPU keeps the console's pace.
         */
        private var scale = 1f
        private var late = 0

        private fun startScale(): Float {
            val short = min(w, h).toFloat()
            var s = (floor(short / 360f * 2f) / 2f).coerceIn(1f, 3f)
            val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? android.app.ActivityManager
            if (am?.isLowRamDevice == true) s = min(s, 1.5f)
            return s
        }

        override fun run() {
            // A context half made is let go of, not left to the process.
            if (!initEgl()) { Log.w(TAG, "EGL init failed"); teardown(); return }
            scale = startScale()
            runCatching {
                gl.init()
                biosFile?.let { Ps2Music.setBios(it) }
                val bios = biosFile?.let { Ps2Bios.open(it) }
                if (biosFile != null && bios == null) error("not a BIOS PS2 Mode can read: ${biosFile.name}")
                scene = Ps2Scene(gl, bios, keptSelection, keptClock, onExit = { post { onExit() } }, onClose = { post { onClose() } }, onOpen = { i, silent -> post { onOpen(i, silent) } })
            }.onFailure {
                // Said, not left black: the screen would stay dark with no word of why.
                Log.w(TAG, "PS2 Mode init failed", it)
                post { onUnreadable() }
            }
            var last = System.nanoTime()
            var clock = keptClock
            var covered = false
            var blanked = false
            // Under the Browser (it comes back from black after it), and the card frames put on the screen.
            var underBrowser = false
            var cardFrames = 0
            var cdFrames = 0
            while (running) {
                if (paused) {
                    scene?.pauseAudio(true)
                    LockSupport.park(this)
                    last = System.nanoTime()
                    // Only when it really resumed: park can return early, still paused.
                    if (!paused) scene?.pauseAudio(false)
                    continue
                }
                // System Configuration stands in its room, drawn here under its text; PS2 Mode's
                // other screens cover the main menu while they are open: nothing to draw.
                val kind = Ps2Room.kind
                val room = kind != Ps2Room.Kind.NONE && !Ps2Ui.panelOpen()
                val inGame = Ps2InGame.open.value
                if (!room && (Ps2Ui.takesPad() || Ps2Ui.panelOpen() || inGame)) {
                    // Under the Browser (or with its lists held by the in-game menu) the scene's last
                    // picture is never what shows next: the main menu comes back from black, a game
                    // takes the screen. Kept, it showed for a frame or two as the Browser went (the
                    // pink of its card room leaving it, the main menu as a game started): cleared once.
                    if ((Ps2Room.underBrowser || inGame) && !blanked) {
                        blank()
                        EGL14.eglSwapBuffers(display, surface)
                        blanked = true
                    }
                    if (Ps2Room.underBrowser) underBrowser = true
                    // Covered, its card frames are no longer on the screen: they count again from 0.
                    cardFrames = 0
                    covered = true
                    runCatching { sleep(50) }
                    continue
                }
                blanked = false
                waitBeat()
                if (!running || paused) continue
                val start = System.nanoTime()
                var drewCards = false
                var drewCd = false
                val dt = ((start - last) / 1e9).coerceIn(0.0, 0.1)
                last = start
                clock += dt
                runCatching {
                    val s = scene
                    when {
                        s == null -> blank()
                        room && kind == Ps2Room.Kind.SYSCONF -> s.room(clock.toFloat(), dt.toFloat(), w, h, scale)
                        room && kind == Ps2Room.Kind.CARDS -> { drewCards = s.cards(w, h, scale) }
                        room && kind == Ps2Room.Kind.CD -> { drewCd = s.cd(w, h, scale) }
                        room -> s.orbScreen(clock.toFloat(), w, h, scale)
                        else -> {
                            // Back from the Browser the menu comes up as the BIOS brings it then, from
                            // now, whatever this scene saw of the way in (it may have been made since).
                            if (covered) { if (underBrowser) s.backFromBrowser() else s.uncovered() }
                            underBrowser = false
                            while (true) { val b = Ps2Input.poll() ?: break; s.press(b) }
                            while (true) { val t = taps.poll() ?: break; s.tap(t.first, t.second) }
                            s.frame(clock.toFloat(), dt.toFloat(), w, h, scale)
                        }
                    }
                }.onFailure { Log.w(TAG, "frame", it) }
                covered = room && covered
                keptClock = clock
                scene?.let { keptSelection = it.selected }
                if (!EGL14.eglSwapBuffers(display, surface)) running = false
                // The Browser's cards stand aside for the scene's once two of its frames are on the
                // screen: told at the first, they left a frame or two of black before it showed.
                // Only while the room is still the cards': a frame begun as theirs and finished after the
                // room moved on (the Browser leaving) set it again once it had been cleared, and the
                // Browser's own room then stood aside over a dark scene for the whole of its way out.
                if (drewCards) {
                    if (++cardFrames >= 2 && !Ps2Room.cardsDrawn.value && Ps2Room.kind == Ps2Room.Kind.CARDS) Ps2Room.cardsDrawn.value = true
                } else cardFrames = 0
                // The same for the CD Player's room: the CD screen draws the Browser's room until
                // two of the scene's own frames of it are on the screen (it went black in between).
                if (drewCd) {
                    if (++cdFrames >= 2 && !Ps2Room.cdDrawn.value && Ps2Room.kind == Ps2Room.Kind.CD) Ps2Room.cdDrawn.value = true
                } else cdFrames = 0
                adapt(System.nanoTime() - start)
            }
            scene?.release()
            teardown()
        }

        /** Frames that run past the beat for a second or so bring the scale down a step. */
        private fun adapt(busy: Long) {
            val budget = max(1L, FRAME_NS / beatPeriod) * beatPeriod
            late = if (busy > budget * 9 / 10) late + 1 else max(0, late - 1)
            if (late > 45 && scale > 1f) {
                scale = max(1f, scale - 0.5f)
                late = 0
                Log.i(TAG, "PS2 Mode drawn at ${scale}x to keep pace")
            }
        }

        private fun blank() {
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
            GLES30.glViewport(0, 0, w, h)
            GLES30.glColorMask(true, true, true, true)
            GLES30.glClearColor(0f, 0f, 0f, 1f)
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        }

        private fun initEgl(): Boolean {
            display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            if (display == EGL14.EGL_NO_DISPLAY) return false
            val ver = IntArray(2)
            if (!EGL14.eglInitialize(display, ver, 0, ver, 1)) return false
            val attribs = intArrayOf(
                EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT or 0x40,
                EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_NONE,
            )
            val cfg = arrayOfNulls<EGLConfig>(1); val num = IntArray(1)
            if (!EGL14.eglChooseConfig(display, attribs, 0, cfg, 0, 1, num, 0) || num[0] == 0) return false
            ctx = EGL14.eglCreateContext(display, cfg[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0)
            if (ctx == EGL14.EGL_NO_CONTEXT) return false
            surface = EGL14.eglCreateWindowSurface(display, cfg[0], st, intArrayOf(EGL14.EGL_NONE), 0)
            if (surface == EGL14.EGL_NO_SURFACE) return false
            return EGL14.eglMakeCurrent(display, surface, surface, ctx)
        }

        private fun teardown() {
            if (display != EGL14.EGL_NO_DISPLAY) {
                // Everything this context made goes with it, and is gone from the GPU before the next
                // run's context starts making its own.
                runCatching { GLES30.glFinish() }
                EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
                if (surface != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(display, surface)
                if (ctx != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(display, ctx)
                // The display stays: other GL users in the app (the save icons, the regular UI's
                // background) share it, and ending it under them ends their contexts too.
                EGL14.eglReleaseThread()
            }
            display = EGL14.EGL_NO_DISPLAY; ctx = EGL14.EGL_NO_CONTEXT; surface = EGL14.EGL_NO_SURFACE
        }
    }

    internal companion object {
        const val TAG = "Ps2View"


        /** Frame pixels a finger moves before a touch counts as a drag, and per row it steps. */
        const val TOUCH_SLOP = 12f
        const val DRAG_STEP = 40f

        /** A beat of the console's 60 frames a second. */
        const val FRAME_NS = 16_683_333L

        /**
         * Where the frame goes in a w x h surface, GL viewport terms {x, y, width, height}: the whole
         * of a 4:3 or wider screen (the frame widens to fill it), a 4:3 band across a narrower one.
         */
        fun letterbox(w: Int, h: Int): IntArray {
            val aspect = 4f / 3f
            return when {
                // The whole screen, whatever its shape: the frame widens to a wide one and grows
                // taller for a tall one ([Ps2Gl.frameHeight]).
                Ps2Aspect.full -> intArrayOf(0, 0, w, h)
                w.toFloat() / h.coerceAtLeast(1) < aspect -> {
                    val vh = (w / aspect).toInt()
                    intArrayOf(0, (h - vh) / 2, w, vh)
                }
                // The console's 4:3 asked for: a band in the middle, black at the sides.
                Ps2Aspect.fourThree -> {
                    val vw = (h * aspect).toInt()
                    intArrayOf((w - vw) / 2, 0, vw, h)
                }
                else -> intArrayOf(0, 0, w, h)
            }
        }
    }
}

private operator fun IntArray.component1() = this[0]
private operator fun IntArray.component2() = this[1]
private operator fun IntArray.component3() = this[2]
private operator fun IntArray.component4() = this[3]

/**
 * The boot and the main menu, rebuilt from the BIOS's own draws (GS dumps of the real BIOS running
 * in ARMSX2). Times are seconds since PS2 Mode started, on the console's schedule.
 *
 * The boot is a camera flying forward and rolling through six fog planes, past five glass cubes and
 * a few drifting lights. It pops in at 0.9 s, shows ARMSX2 where the BIOS shows its maker, rushes
 * ahead from 5 s and fades to black over 6.45-7.0 s. Seven orbs then gather from 7.35 s and ride a
 * ring the clock turns, as the BIOS's do; the menu itself appears at 9.25 s.
 */
internal class Ps2Scene(
    private val gl: Ps2Gl,
    bios: Ps2Bios?,
    keptSelection: Int,
    /** The session's clock when this scene starts: past the boot, the scene goes on rather than boots. */
    resumedAt: Double,
    private val onExit: () -> Unit,
    private val onClose: () -> Unit,
    private val onOpen: (Int, Boolean) -> Unit,
) {
    private val ok = bios != null
    private val fog = IntArray(3)
    private var stone = 0
    private var bootMaskA = 0
    private var bootMaskB = 0
    private var softDisc = 0
    private var hardDisc = 0
    private var buttons = 0
    private var fontTex = 0
    private var font: Ps2Font? = null
    /** The boot's frame and its glass's copy, a field each as the console draws them, at the scene's scale. */
    private lateinit var target: Ps2Gl.Target
    private lateinit var scratch: Ps2Gl.Target
    private var builtW = -1
    private var builtH = -1
    private var builtScale = 0f
    private var builtTall = false

    /**
     * Sets the frame for a [w] x [h] surface at [scale] times the console's resolution, and makes
     * the targets again when either changed.
     */
    private fun prepare(w: Int, h: Int, scale: Float) {
        val (_, _, vw, vh) = Ps2View.letterbox(w, h)
        val tall = Ps2Aspect.full
        gl.setFrame(vw, vh, scale, tall)
        if (vw == builtW && vh == builtH && scale == builtScale && tall == builtTall) return
        if (builtW >= 0) { target.release(); scratch.release() }
        val tw = (gl.frameW * scale).roundToInt().coerceAtLeast(1)
        val th = (gl.fieldH * scale).roundToInt().coerceAtLeast(1)
        target = Ps2Gl.Target(tw, th)
        scratch = Ps2Gl.Target(tw, th)
        sysRoom?.resize(tw, th)
        builtW = vw; builtH = vh; builtScale = scale; builtTall = tall
    }

    /** Draws the frame on the screen: the whole surface, or the band [Ps2View.letterbox] gives a narrow one. */
    private fun present(src: Ps2Gl.Target?, w: Int, h: Int) {
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(0, 0, w, h)
        GLES30.glColorMask(true, true, true, true)
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        // The screen keeps the alpha of 1 it was cleared to: the scene's frames carry the GS's own
        // alphas (the cubes' masks, the orbs' glow, the text's soft edges), and copied to the screen
        // they made it see-through there, showing whatever was under the app (the last picture a game
        // or the BIOS left on its surface) in the cubes and behind the orbs. Colour only from here on;
        // the targets write alpha again as they are bound.
        GLES30.glColorMask(true, true, true, false)
        val (vx, vy, vw, vh) = Ps2View.letterbox(w, h)
        GLES30.glViewport(vx, vy, vw, vh)
        if (src != null) gl.blit(src, Ps2Gl.Blend.OPAQUE)
    }

    @Volatile private var music: ShortArray? = null
    private var musicTrack: AudioTrack? = null
    /**
     * The boot's music has had its moment: a scene made again after it (its view given back, or
     * System Configuration's room drawn first) never plays it, as one that went on to the main menu
     * from System Configuration did, the startup music sounding as the room went away.
     */
    private var musicStarted = resumedAt > FOG_IN + 1f

    private var selection = keptSelection
    /** The main menu's chosen row, kept by the view if the scene starts over. */
    val selected: Int get() = selection
    /** Circle's way out, open in the menu's place, and its chosen row ([EXIT_ROWS]; Cancel first). */
    private var exitMenu = false
    private var exitChoice = EXIT_CANCEL
    /** The BIOS frame last drawn. */
    private var lastF = 0f

    /**
     * Going into the Browser (the BIOS frame of the press, else -1): the menu's words go, then its
     * room; the deep blue orb breaks from the ring and flies off; the rest circle on until the
     * Browser opens. [arriveAt]: back from it, the menu comes up again from black, its orbs flying
     * in from deep in the scene in their own colours and the deep blue one from the lower left.
     */
    private var leaveAt = -1f
    private var arriveAt = -1f
    private var opened = false

    /** Where the leaving orb breaks from the ring: the frame, place (frame pixels), size and heading. */
    private var releaseAt = 0f
    private var relX = 0f
    private var relY = 0f
    private var relSize = 1f
    private var relVx = 0f
    private var relVy = 0f
    private var relUx = -1f
    private var relUy = 0f

    /** Where the returning orb starts, from its place on the ring. */
    private var backOx = 0f
    private var backOy = 0f

    /** The menu's words and choices are up. */
    private fun menuUp(f: Float): Boolean = leaveAt < 0f && f >= (if (arriveAt >= 0f) arriveAt + BACK_MENU else MENU_F)

    /** The boot camera's roll for the frame being drawn. */
    private var rc = 1f
    private var rs = 0f

    init {
        if (bios != null) {
            fun tex(name: String, repeat: Boolean = false) = bios.texture(name)?.let { gl.texture(it, repeat = repeat) } ?: 0
            fog[0] = tex("TEXOFOG4", true); fog[1] = tex("TEXOFOG2", true); fog[2] = tex("TEXOFOG1", true)
            stone = tex("TEXOREF", true)
            bootMaskA = bios.alphaMask("TEXOBLP")?.let { gl.texture(it, repeat = true) } ?: 0
            bootMaskB = bios.alphaMask("TEXOBLPR")?.let { gl.texture(it, repeat = true) } ?: 0
            // The glow and the heart carry alpha past the GS's 1.0: kept as stored, added as the GS adds them.
            softDisc = bios.textureGsAlpha("TEXOCRBL")?.let { gl.texture(it) } ?: 0
            hardDisc = bios.textureGsAlpha("TEXOCRLE")?.let { gl.texture(it) } ?: 0
            buttons = tex("TEXCMARU")
            bios.asciiFont()?.let { sheet -> fontTex = gl.texture(sheet); font = Ps2Font(sheet) }
            // The boot's music, made only for a boot that will play it (a scene made again later,
            // the Browser or a game handing the screen back, is past it).
            if (!musicStarted) Thread({
                runCatching {
                    val hd = bios.resource("SNDIMAGE", "SNDBOOTH"); val bd = bios.resource("SNDIMAGE", "SNDBOOTB")
                    val sq = bios.resource("SNDIMAGE", "SNDBOOTS")
                    if (hd != null && bd != null && sq != null) music = Ps2Sound.renderSequence(hd, bd, sq)
                }.onFailure { Log.w(Ps2View.TAG, "boot music", it) }
            }, "ps2-sound").start()
        }
    }

    fun press(b: Ps2Button) {
        if (!menuUp(lastF)) return
        if (exitMenu) {
            when (b) {
                Ps2Button.UP, Ps2Button.DOWN -> {
                    val next = (exitChoice + if (b == Ps2Button.UP) -1 else 1).coerceIn(0, EXIT_ROWS.size - 1)
                    if (next != exitChoice) {
                        exitChoice = next
                        Ps2Sounds.sideways = false; Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                    }
                }
                Ps2Button.CROSS -> chooseExit(exitChoice)
                Ps2Button.CIRCLE -> { exitMenu = false; Ps2Sounds.play(Ps2Sounds.Sfx.CANCEL) }
                else -> {}
            }
            return
        }
        when (b) {
            Ps2Button.UP, Ps2Button.DOWN -> {
                selection = 1 - selection
                Ps2Sounds.sideways = false; Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
            }
            // The Browser is gone into as the BIOS goes: Enter now, the screen once the orbs have
            // flown. The others open at once, with Enter as they open.
            Ps2Button.CROSS -> if (selection == 0) {
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                startLeave(lastF)
            } else onOpen(selection, false)
            Ps2Button.TRIANGLE -> onOpen(2, false)
            Ps2Button.CIRCLE -> { exitMenu = true; exitChoice = EXIT_CANCEL; Ps2Sounds.play(Ps2Sounds.Sfx.OPTION) }
            else -> {}
        }
    }

    /**
     * A tap: on a hint, that button; on a menu row, that row, opened; on a row of the way out, that
     * row, chosen; anywhere else with the way out open, back to the menu.
     */
    fun tap(x: Float, y: Float) {
        if (!menuUp(lastF)) return
        hintAt(x, y)?.let { press(it); return }
        if (exitMenu) {
            val row = ((y - EXIT_TOP + 5f) / EXIT_PITCH).toInt().takeIf { y >= EXIT_TOP - 5f && it in EXIT_ROWS.indices }
            if (row != null && x > 250f) chooseExit(row) else exitMenu = false
            return
        }
        val row = when (y) {
            in 183f..219f -> 0
            in 219f..259f -> 1
            else -> -1
        }
        if (row >= 0 && x > 250f) {
            selection = row
            press(Ps2Button.CROSS)
        }
    }

    /** The hint under a tap, with a finger's margin round each. */
    private fun hintAt(x: Float, y: Float): Ps2Button? {
        if (y !in 380f..430f) return null
        return shownHints.firstOrNull { x in (it.second - 12f)..(it.third + 12f) }?.first
    }

    /** The hints drawn last frame: button, left and right edge in frame pixels. */
    @Volatile private var shownHints: List<Triple<Ps2Button, Float, Float>> = emptyList()

    fun pauseAudio(paused: Boolean) {
        musicTrack?.let { runCatching { if (paused) it.pause() else it.play() } }
    }

    fun release() {
        musicTrack?.let { runCatching { it.stop(); it.release() } }
        musicTrack = null
        // The view goes (a game takes the screen, the app goes behind another): the main theme holds
        // its place, to go on from there when PS2 Mode shows again.
        Ps2Music.hold()
        if (builtW >= 0) { target.release(); scratch.release() }
        sysRoom?.release()
    }

    /** The main menu is in sight again after a screen covered it: back from the Browser, it comes up again. */
    fun uncovered() {
        if (leaveAt >= 0f) arriveNext = true
    }

    /**
     * The Browser has closed: the menu comes up again from black, its orbs flying in, the one that
     * left from the lower left, from the next frame drawn. Timed from the last frame drawn before the
     * Browser covered it, it was long over after a while in the Browser (the orb already in its place),
     * and a scene made while the Browser was up had no way in to come back from at all.
     */
    fun backFromBrowser() {
        arriveNext = true
    }

    /** An arrival waiting for the next frame drawn. */
    private var arriveNext = false

    private fun startLeave(f: Float) {
        leaveAt = f
        arriveAt = -1f
        opened = false
        // It breaks free the first frame after LEAVE_FREE that it heads left, or at LEAVE_LATEST.
        val a = FloatArray(3); val b = FloatArray(3)
        var at = f + LEAVE_LATEST
        var g = f + LEAVE_FREE
        while (g < f + LEAVE_LATEST) {
            ringScreen(LEAVER, g, a); ringScreen(LEAVER, g + 1f, b)
            if (b[0] - a[0] < -1f) { at = g; break }
            g += 1f
        }
        ringScreen(LEAVER, at, a); ringScreen(LEAVER, at + 1f, b)
        releaseAt = at
        relX = a[0]; relY = a[1]; relSize = a[2]
        relVx = b[0] - a[0]; relVy = b[1] - a[1]
        // Not heading left even then: it sets off left from where it is.
        if (relVx > -1f) { relVx = -2.5f; relVy = 0f }
        val len = hypot(relVx, relVy).coerceAtLeast(1e-3f)
        relUx = relVx / len; relUy = relVy / len
    }

    private fun startArrive(f: Float) {
        leaveAt = -1f
        arriveAt = f
        val a = FloatArray(3)
        ringScreen(LEAVER, f, a)
        backOx = gl.left + BACK_FROM_X - a[0]
        backOy = BACK_FROM_Y - a[1]
    }

    fun frame(t: Float, dt: Float, w: Int, h: Int, scale: Float) {
        draws++
        prepare(w, h, scale)
        val f = t * FIELDS
        lastF = f
        syncClock(f)
        if (arriveNext) { arriveNext = false; startArrive(f) }
        if (!musicStarted && t >= FOG_IN) {
            music?.let { musicTrack = Ps2Sound.play(it); musicStarted = true; music = null }
            if (t > FOG_IN + 1f) musicStarted = true // never start it late
        }
        // The main theme from the menu on, as the boot's music ends.
        if (ok && f >= MENU_F) Ps2Music.play(Ps2Music.Theme.MENU)
        if (leaveAt >= 0f && f >= leaveAt + LEAVE_OPEN) {
            if (!opened) { opened = true; onOpen(0, true) }
            // The Browser had nothing to open: the menu comes back.
            else if (f >= leaveAt + LEAVE_OPEN + 60f) startArrive(f)
        }

        val room = sysRoom
        val onStage = ok && room != null && f >= ORBS_F
        if (onStage) {
            menuStage(f)
            room!!.draw(f, clockNow(), stage) { fr, cp -> orbs(f, fr, cp) }
        } else {
            target.bind()
            GLES30.glClearColor(0f, 0f, 0f, 1f)
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
            if (ok && t >= FOG_IN && t < BLACK_TO) boot(t)
        }

        // Present: the frame, then the text and fades, which the console draws sharp.
        present(if (onStage) room!!.frame else target, w, h)
        if (!ok) return
        title(t)
        fade(t)
        if (menuUp(f) && !Ps2Mode.menuShown.value) runCatching { Ps2Mode.menuShown.value = true }
        if (menuUp(f) || (leaveAt >= 0f && f < leaveAt + LEAVE_TEXT)) menu()
    }

    /**
     * The main menu's stage at BIOS frame [f]: until the menu itself shows, the orbs come up under
     * black that clears one level a frame from frame 426; from frame 555 the veil with its window
     * about the ring, over black. The BIOS's darkened tunnel (lift -40) shows through that window too
     * dim to see; drawn here it came out a step or two brighter, a pale crescent under the orbs, so
     * the menu at rest leaves it out. Back from System Configuration, which hands the menu its tunnel
     * at -40, it fades to black first ([restFade]).
     */
    private fun menuStage(f: Float) {
        stage.rods = false
        stage.cubes = 0
        stage.lift = -40f
        when {
            // Going into the Browser: the orbs alone on black.
            leaveAt >= 0f -> {
                val shown = f - leaveAt < LEAVE_ROOM
                stage.tunnel = false
                stage.veil = if (shown) 128f else 0f
                stage.black = 0f
            }
            // Coming up from black, at the boot and back from the Browser: the orbs come first.
            f < (if (arriveAt >= 0f) arriveAt + BACK_MENU else MENU_F) -> {
                stage.tunnel = false
                stage.veil = 0f
                stage.black = (128f - (f - (if (arriveAt >= 0f) arriveAt else BLACK_F))).coerceIn(0f, 128f)
            }
            else -> {
                val dark = restFade()
                stage.tunnel = dark < 1f
                stage.lift = -40f - 60f * dark
                stage.veil = 128f
                stage.black = 0f
            }
        }
    }

    /** The draw the menu was last at rest in, and when it came to rest back from System Configuration (0 if not). */
    private var restDrawn = -10L
    private var restFromRoomNs = 0L

    /** How far the menu's tunnel has faded to black at rest: 1 at once, eased over [REST_FADE_S] when System Configuration hands back. */
    private fun restFade(): Float {
        if (restDrawn != draws - 1) restFromRoomNs = if (roomDrawn == draws - 1) System.nanoTime() else 0L
        restDrawn = draws
        if (restFromRoomNs == 0L) return 1f
        val x = ((System.nanoTime() - restFromRoomNs) / 1e9f / REST_FADE_S).coerceIn(0f, 1f)
        return x * x * (3f - 2f * x)
    }

    private val stage = Ps2SysRoom.Stage()

    /** The time the room's clock shows: PS2 Mode's ([Ps2Clock.now]), or the one Clock Adjustment is setting. */
    private fun clockNow(): Ps2SysRoom.Clock {
        val now = java.time.Instant.ofEpochMilli(Ps2Clock.now()).atZone(java.time.ZoneId.systemDefault()).toLocalTime()
        return Ps2SysRoom.Clock(now.hour, now.minute, now.second + now.nano / 1e9f)
    }

    /**
     * The main menu's ring of orbs with no menu under it: Version Information, and PS2 Mode's other
     * rows and pages, draw their text beside it.
     */
    fun orbScreen(t: Float, w: Int, h: Int, scale: Float) {
        draws++
        prepare(w, h, scale)
        val f = max(t * FIELDS, MENU_F)
        lastF = f
        syncClock(f)
        leaveAt = -1f
        arriveAt = -1f
        if (ok) Ps2Music.play(Ps2Music.Theme.MENU)
        val room = sysRoom
        if (ok && room != null) {
            menuStage(f)
            room.draw(f, clockNow(), stage) { fr, cp -> orbs(f, fr, cp) }
        }
        present(if (ok) room?.frame else null, w, h)
    }

    // ---- the boot ----

    /** How far the camera has flown, in depth units: steady from the start, rushing from 5 s. */
    private fun travel(t: Float): Float {
        val s = t - 1.3f
        val r = max(0f, t - 5f)
        return 3.7876e-4f * s + 1.6517e-5f * s * s + 2.408e-3f * r * r + 2.6751e-4f * r * r * r
    }

    /**
     * Where a point of the camera's space lands in the frame: (x, y) are frame pixels at depth 1,
     * z the depth; the frame turns with the camera's roll about its centre.
     */
    private fun px(x: Float, y: Float, z: Float) = 320f + (x * rc - y * rs) / z
    private fun py(x: Float, y: Float, z: Float) = 224f + (x * rs + y * rc) / z

    private fun boot(t: Float) {
        val f = t * FIELDS
        val c = travel(t)
        // The fog keeps its own depth scale; the roll is the one the cubes measure, from -4.56 degrees.
        val roll = -4.56f * DEG + bootRoll(f)
        rc = cos(roll); rs = sin(roll)
        // The towers of the games played stand under the fog, drawn first as the BIOS draws them,
        // seen by the cubes' camera.
        towers?.let { val r = bootRoll(f); it.draw(bootTravel(f), cos(r), sin(r)) }
        fogPlanes(t, c)
        lights(f)
        bootCubes(f)
    }

    /**
     * The boot camera, as the real BIOS's cubes place it: how far it has flown into the scene (in
     * the cubes' units, half a cube's edge) and how far it has rolled (radians), both steady from
     * frame 78 and rushing from frame 300.
     */
    private fun bootTravel(f: Float): Float {
        val d = f - 78f; val r = max(0f, (f - 300f) / FIELDS)
        return 0.010414f * d + 7.2e-6f * d * d + 5.0f * r * r
    }

    private fun bootRoll(f: Float): Float {
        val r = max(0f, (f - 300f) / FIELDS)
        return (0.05652f * (f - 78f) + 20.7f * r * r) * DEG
    }

    /**
     * Six fog planes, evenly spaced in depth, each a grid of TEXOFOG cells (32 texels a cell) whose
     * texture drifts sideways, faster on the nearer planes. A vertex's colour falls off from the
     * planes' shared centre as (1 - (r / 3.2 cells)^2)^2; the planes are added at FIX 20.
     */
    private fun fogPlanes(t: Float, c: Float) {
        val ox = FloatArray(4); val oy = FloatArray(4); val lit = FloatArray(4)
        for (j in 0 until 6) {
            val z = FOG_FAR - FOG_STEP * j - c
            if (z <= 1e-4f) continue
            val cell = 1f / z
            val cellY = cell * ASPECT
            val cx = px(FOG_X, FOG_Y, z)
            val cy = py(FOG_X, FOG_Y, z)
            val reach = 3.2f * cell
            val u0 = (FOG_U[j] + FOG_DRIFT[j] * (t - 1.3f)) / 64f
            val n = ceil(reach / cellY).toInt()
            for (gy in -n until n) for (gx in -n until n) {
                var any = false
                for (k in 0 until 4) {
                    val ix = gx + (k and 1); val iy = gy + (k shr 1)
                    val x = ix * cell; val y = iy * cellY
                    ox[k] = cx + x * rc - y * rs
                    oy[k] = cy + x * rs + y * rc
                    val d = 1f - (x * x + y * y) / (reach * reach)
                    lit[k] = if (d > 0f) d * d else 0f
                    if (lit[k] > 0f) any = true
                }
                if (!any) continue
                fun vtx(k: Int) {
                    val ix = gx + (k and 1); val iy = gy + (k shr 1)
                    gl.v(ox[k], oy[k], ix * 0.5f + u0, iy * 0.5f + 0.5f, 19f * lit[k], 30f * lit[k], 76f * lit[k], 128f)
                }
                vtx(0); vtx(1); vtx(2); vtx(1); vtx(2); vtx(3)
            }
            gl.flush(fog[j % 3], Ps2Gl.Blend.ADD_FIXED, fix = 20)
        }
    }

    /**
     * The four drifting lights, where the real BIOS draws them frame by frame (their paths measured
     * every 12 frames from frame 78, here run through a Catmull-Rom curve): each a soft TEXOCRBL glow
     * of its colour round a small white one, both laid four times along its last four frames (alpha
     * 4, 9, 14, 19 and 2, 4, 7, 9, newest brightest), over a trail of its places every 8 frames back,
     * fading over 15 points. Glows add as the GS adds them, in its whole steps (so the faint layers
     * fade out where the console's do); so do the trails, which the BIOS draws antialiased (the GS
     * blends those by their coverage), so they lay their light over the fog.
     */
    private fun lights(f: Float) {
        if (f < LIGHTS_F) return
        val p = FloatArray(3)
        for ((k, path) in LIGHT_PATHS.withIndex()) {
            val col = LIGHT_COLOURS[k]
            if (!lightAt(path, f, p)) continue
            var lx = p[0]; var ly = p[1]
            val points = min(15, 1 + ((f - LIGHTS_F) / 8f).toInt())
            for (i in 1 until points) {
                if (!lightAt(path, f - 8f * i, p)) break
                val fade = 1f - i / 16f
                val prev = 1f - (i - 1) / 16f
                gl.line(lx, ly, p[0], p[1], col[0] * prev, col[1] * prev, col[2] * prev, 128f, col[0] * fade, col[1] * fade, col[2] * fade, 128f)
                lx = p[0]; ly = p[1]
            }
        }
        gl.flush(0, Ps2Gl.Blend.ADD_COVER)
        for ((k, path) in LIGHT_PATHS.withIndex()) {
            val col = LIGHT_COLOURS[k]
            for (layer in 0 until 4) {
                if (!lightAt(path, f - (3 - layer), p)) continue
                val w = p[2] * 0.5f; val h = p[2] * 0.4565f
                gl.sprite(p[0] - w, p[1] - h, p[0] + w, p[1] + h, 0f, 0f, 1f, 1f, col[0], col[1], col[2], GLOW_ALPHA[layer])
                val hw = w * 0.312f; val hh = h * 0.312f
                gl.sprite(p[0] - hw, p[1] - hh, p[0] + hw, p[1] + hh, 0f, 0f, 1f, 1f, 128f, 128f, 128f, HEART_ALPHA[layer])
            }
        }
        gl.flush(softDisc, Ps2Gl.Blend.ADD_GS)
    }

    /**
     * A light's place at frame [f] into [out] (x, y and glow size in frame pixels). Before the first
     * measured frame and after the last the path runs on in a straight line.
     */
    private fun lightAt(path: FloatArray, f: Float, out: FloatArray): Boolean {
        val n = path.size / 3
        val s = (f - LIGHT_FROM) / LIGHT_STEP
        if (s > n - 1) {
            // Past its last measured place (it was coming past the camera at the screen's edge) the
            // light runs on as it was going, off the screen as the BIOS's do into the fade; dropped
            // there, two of them went out on screen just before it.
            val e = s - (n - 1)
            for (c in 0..2) out[c] = path[(n - 1) * 3 + c] + (path[(n - 1) * 3 + c] - path[(n - 2) * 3 + c]) * e
            return true
        }
        if (s < 0f) {
            for (c in 0..2) out[c] = path[c] + (path[3 + c] - path[c]) * s
            return true
        }
        val i = s.toInt().coerceAtMost(n - 2); val u = s - i
        for (c in 0..2) {
            val p0 = path[max(0, i - 1) * 3 + c]; val p1 = path[i * 3 + c]
            val p2 = path[(i + 1) * 3 + c]; val p3 = path[min(n - 1, i + 2) * 3 + c]
            out[c] = 0.5f * (2f * p1 + (p2 - p0) * u + (2f * p0 - 5f * p1 + 4f * p2 - p3) * u * u + (3f * p1 - p0 - 3f * p2 + p3) * u * u * u)
        }
        return true
    }

    private val corner = Array(8) { FloatArray(3) }
    private val faceN = Array(6) { FloatArray(3) }
    private val faceC = Array(6) { FloatArray(3) }
    private val faceNear = BooleanArray(6)

    /**
     * The five glass cubes, fixed in the scene as the real BIOS's are (each spinning on its own axis)
     * and seen by the flying, rolling camera, drawn pass for pass as the BIOS draws them: the frame
     * copied; the far faces into the copy looking through to the frame (bent along each face's normal,
     * tinted by how square it faces the eye), then the TEXOREF reflection twice, each time through an
     * alpha mask (TEXOBLP, then TEXOBLPR); the near faces into the frame looking through the copy,
     * with the reflection the same way, a little brighter.
     */
    private fun bootCubes(f: Float) {
        val travel = bootTravel(f)
        val roll = bootRoll(f)
        val cr = cos(roll); val sr = sin(roll)
        val spin = FloatArray(9); val m = FloatArray(9); val base = FloatArray(9)
        for (cube in BOOT_CUBES) {
            // Its turn: the spin since frame 78 after its pose then, in the scene; the camera's roll on top.
            rotationOf(cube[3], cube[4], cube[5], base)
            rotationOf(cube[6] * (f - 78f), cube[7] * (f - 78f), cube[8] * (f - 78f), spin)
            multiply(spin, base, m)
            val cz = cube[2] - travel
            if (cz < 2.5f) continue
            for (i in 0 until 8) {
                val lx = if (i and 4 != 0) 1f else -1f; val ly = if (i and 2 != 0) 1f else -1f; val lz = if (i and 1 != 0) 1f else -1f
                val wx = cube[0] + m[0] * lx + m[1] * ly + m[2] * lz
                val wy = cube[1] + m[3] * lx + m[4] * ly + m[5] * lz
                val wz = cube[2] + m[6] * lx + m[7] * ly + m[8] * lz
                corner[i][0] = wx * cr - wy * sr; corner[i][1] = wx * sr + wy * cr; corner[i][2] = wz - travel
            }
            if (corner.any { it[2] < 1f }) continue
            for (face in 0 until 6) {
                val axis = face shr 1; val sg = if (face and 1 == 0) -1f else 1f
                val nx = m[axis] * sg; val ny = m[3 + axis] * sg; val nz = m[6 + axis] * sg
                faceN[face][0] = nx * cr - ny * sr; faceN[face][1] = nx * sr + ny * cr; faceN[face][2] = nz
                var sx = 0f; var sy = 0f; var sz = 0f
                for (c in CUBE_FACE_CORNERS[face]) { sx += corner[c][0]; sy += corner[c][1]; sz += corner[c][2] }
                faceC[face][0] = sx / 4f; faceC[face][1] = sy / 4f; faceC[face][2] = sz / 4f
                faceNear[face] = faceN[face][0] * faceC[face][0] + faceN[face][1] * faceC[face][1] + faceN[face][2] * faceC[face][2] < 0f
            }
            // The copy: the frame as it stands.
            scratch.bind()
            gl.blit(target, Ps2Gl.Blend.OPAQUE)
            glassFaces(near = false)
            target.bind()
            glassFaces(near = true)
        }
    }

    /** One side of a cube: the look-through, then the two masked reflections. */
    private fun glassFaces(near: Boolean) {
        // The look-through: into the copy from the frame for the far faces, into the frame from the copy for the near.
        for (face in 0 until 6) {
            if (faceNear[face] != near) continue
            val n = faceN[face]; val c = faceC[face]
            val cosv = abs(n[0] * c[0] + n[1] * c[1] + n[2] * c[2]) / sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2])
            val g = (1f - cosv) * (1f - cosv)
            val tr = if (near) 128f else min(128f, 106f + 15f * g)
            val tb = if (near) 128f else min(128f, 121f + 15f * g)
            val dx = (if (near) -405f else -369f) * n[0] / c[2]
            val dy = (if (near) -295.7f else -263.4f) * n[1] / c[2]
            for (k in STRIP) {
                val p = corner[CUBE_FACE_CORNERS[face][k]]
                val x = 320f + 512f * p[0] / p[2]; val y = 224f + 481.4f * p[1] / p[2]
                gl.v(x, y, gl.su(x + dx), gl.sv(y + dy), tr, tr, tb, 128f)
            }
        }
        gl.flush(if (near) scratch.tex else target.tex, Ps2Gl.Blend.OPAQUE)
        for (mask in 0..1) {
            // The mask: the face's alpha from TEXOBLP (then TEXOBLPR), the whole texture across it.
            for (face in 0 until 6) {
                if (faceNear[face] != near) continue
                for (k in STRIP) {
                    val p = corner[CUBE_FACE_CORNERS[face][k]]
                    gl.v(320f + 512f * p[0] / p[2], 224f + 481.4f * p[1] / p[2], (k and 1).toFloat(), (k shr 1).toFloat(), 128f, 128f, 128f, 128f)
                }
            }
            gl.flush(if (mask == 0) bootMaskA else bootMaskB, Ps2Gl.Blend.MASK)
            // The reflection through it: TEXOREF looked up by the face's normal and the eye's ray,
            // faint, brighter toward the edge.
            for (face in 0 until 6) {
                if (faceNear[face] != near) continue
                val n = faceN[face]; val c = faceC[face]
                val cosv = abs(n[0] * c[0] + n[1] * c[1] + n[2] * c[2]) / sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2])
                val g = (1f - cosv) * (1f - cosv)
                val lr = if (near) 11f + 6f * g else 7f + 4f * g
                val lb = if (near) 12f + 7f * g else 8f + 5f * g
                for (k in STRIP) {
                    val p = corner[CUBE_FACE_CORNERS[face][k]]
                    val len = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2])
                    val vx = p[0] / len; val vy = p[1] / len
                    val u = if (near) 63.98f + 64.2f * n[1] + 85.1f * vy else 64.09f - 32.75f * n[1] + 77.82f * vy
                    val v = if (near) 64.02f + 66.19f * n[0] + 84.61f * vx else 63.87f - 33.53f * n[0] + 76.36f * vx
                    gl.v(320f + 512f * p[0] / p[2], 224f + 481.4f * p[1] / p[2], u / 128f, v / 128f, lr, lr, lb, 128f)
                }
            }
            gl.flush(stone, Ps2Gl.Blend.ADD_DEST)
        }
    }

    /** The rotation by the vector (x, y, z) (its length the angle), row-major, into [out]. */
    private fun rotationOf(x: Float, y: Float, z: Float, out: FloatArray) {
        val a = sqrt(x * x + y * y + z * z)
        if (a < 1e-9f) { out.fill(0f); out[0] = 1f; out[4] = 1f; out[8] = 1f; return }
        val r = rotation(floatArrayOf(x / a, y / a, z / a), a)
        r.copyInto(out)
    }

    private fun multiply(a: FloatArray, b: FloatArray, out: FloatArray) {
        for (i in 0..2) for (j in 0..2) out[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j]
    }

    /** ARMSX2 where the BIOS shows its maker: centred on the same line, on its schedule and opacity. */
    private fun title(t: Float) {
        val f = font ?: return
        val a = when {
            t < TITLE_IN -> 0f
            t < TITLE_IN + TITLE_FADE -> (t - TITLE_IN) / TITLE_FADE
            t < TITLE_OUT -> 1f
            t < TITLE_OUT + TITLE_FADE -> (TITLE_OUT + TITLE_FADE - t) / TITLE_FADE
            else -> 0f
        }
        if (a <= 0f) return
        val text = "ARMSX2"
        val spacing = 2f
        val w = f.width(text) + spacing * (text.length - 1)
        // The BIOS's maker stands with its capitals on rows 216-236; the font's capitals sit on rows 10-31 of its cells.
        f.draw(gl, text, 320f - w / 2f, 206f, 128f, 128f, 128f, 112f * a, 1f, spacing)
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
    }

    /** The boot fades to black after the rush. */
    private fun fade(t: Float) {
        val a = ((t - BLACK_FROM) / (BLACK_TO - BLACK_FROM)).coerceIn(0f, 1f)
        if (a <= 0f || t >= BLACK_TO) return
        gl.fill(0f, 0f, 0f, 128f * a)
        gl.flush(0, Ps2Gl.Blend.ALPHA)
    }

    // ---- the orbs ----

    /**
     * The BIOS sets its orbs by the clock, so the ring's look is the time of day: here PS2 Mode's
     * ([Ps2Clock.now]), as the console's is the one its System Configuration keeps. [wallNow] is the time of day
     * (seconds since local midnight) read at frame [wallF]; any other frame's is a 1 / [FIELDS]
     * second step a frame from it, so a trail's older points are the orbs' places at their own times.
     */
    private var wallF = 0f
    private var wallNow = 0.0

    private fun syncClock(f: Float) {
        wallF = f
        wallNow = java.time.Instant.ofEpochMilli(Ps2Clock.now()).atZone(java.time.ZoneId.systemDefault()).toLocalTime().toNanoOfDay() / 1e9
    }

    /**
     * Each orb's own colour (orb k the BIOS's colour k: blue, green, cyan, red, magenta, orange and
     * white), which the BIOS takes in a straight line to the menu's blue (48, 98, 128) over 128
     * frames: at the boot from frame 426 (so the orbs are a quarter of the way there as they come
     * in), and back from the Browser as the menu comes up from black.
     */
    private val pureColour = arrayOf(
        floatArrayOf(0f, 0f, 128f), floatArrayOf(0f, 127f, 1f), floatArrayOf(0f, 127f, 128f), floatArrayOf(127f, 0f, 1f),
        floatArrayOf(127f, 0f, 68f), floatArrayOf(127f, 68f, 1f), floatArrayOf(127f, 127f, 128f),
    )

    private val orb = FloatArray(3)

    /**
     * Orb [k] at BIOS frame [f] in the console's camera space ([orb] = x, y, z), placed as the BIOS
     * places it, from the clock: on a ring about the hub at (k + 21) times the seconds hand's angle
     * round it, so the spacing between neighbours is the seconds hand itself (the seven bunch as a
     * minute turns and fan out as it goes on); the ring flipped about its axis by the seconds hand
     * (eased, a degree behind) less 1100 times the minute hand; that axis turned in the clock's face
     * by the hour hand; the face square to the camera, which the BIOS tilts 0.031 about x and 0.145
     * about y. The radius is 10 + 7.25 f3, f3 easing a 200th of the way a frame from 0 at frame 420
     * toward the minute hand's turn (minutes / 60), so the ring grows through each hour and shrinks
     * back as the next begins. The orbs come in on that same ring from far out, its radius falling
     * from about 63 at frame 456 by frame 540 (as the BIOS's gather measures, 22 frames a step of e).
     * Back from the Browser the ring comes in from twice as deep, a step of e every 30 frames.
     */
    private fun orbAt(k: Int, f: Float) {
        val day = wallNow + (f - wallF) / FIELDS
        val sec = ((day % 60.0) + 60.0) % 60.0
        val minutes = (((day / 60.0) % 60.0) + 60.0) % 60.0
        val hours = (((day / 3600.0) % 24.0) + 24.0) % 24.0
        val secAngle = sec * (PI / 30.0)
        val phi = (k + 21) * secAngle
        val flip = secAngle - SECONDS_LAG - minutes * (PI / 30.0) * MINUTE_FLIP
        val hour = hours * (PI / 6.0)
        val r = ringRadius(f, minutes) + 50.4 * exp((456.0 - f) / 22.0)
        // In the clock: (r sin phi sin flip, -r cos phi, r sin phi cos flip), the hour hand turning it.
        val sp = kotlin.math.sin(phi); val cp = kotlin.math.cos(phi)
        val qx = r * sp * kotlin.math.sin(flip); val qy = -r * cp; val qz = r * sp * kotlin.math.cos(flip)
        val ch = kotlin.math.cos(hour); val sh = kotlin.math.sin(hour)
        val wx = ch * qx - sh * qy; val wy = sh * qx + ch * qy
        val depth = if (arriveAt >= 0f && f >= arriveAt) 1f + BACK_DEPTH * exp(-(f - arriveAt) / BACK_DEPTH_TAU) else 1f
        orb[0] = ORB_CX + (CAM[0] * wx + CAM[1] * wy + CAM[2] * qz).toFloat()
        orb[1] = ORB_CY + (CAM[3] * wx + CAM[4] * wy + CAM[5] * qz).toFloat()
        orb[2] = ORB_CZ * depth + (CAM[6] * wx + CAM[7] * wy + CAM[8] * qz).toFloat()
    }

    /**
     * The ring's radius at frame [f], [minutes] the minute hand's (with its seconds): 10 + 7.25 f3,
     * f3 easing from 0 at frame 420 toward minutes / 60; when the hour turned since, from where it
     * had got to (the minutes all but 60) down toward the new hour's.
     */
    private fun ringRadius(f: Float, minutes: Double): Double {
        val n = (f - RING_EASE_F).toDouble()
        if (n <= 0.0) return 10.0
        val target = minutes / 60.0
        val sinceHour = minutes * 60.0 * FIELDS
        val f3 = if (sinceHour < n) {
            val atTurn = 1.0 - RING_EASE.pow(n - sinceHour)
            atTurn * RING_EASE.pow(sinceHour) + target * (1.0 - RING_EASE.pow(sinceHour))
        } else {
            target * (1.0 - RING_EASE.pow(n))
        }
        return 10.0 + 7.25 * f3
    }

    /** Orb [k]'s place on its ring at frame [f] on screen: frame x, y and its size (1 at the hub's depth); false when behind the eye. */
    private fun ringScreen(k: Int, f: Float, out: FloatArray): Boolean {
        orbAt(k, f)
        if (orb[2] < 5f) return false
        out[0] = 320f + 512f * orb[0] / orb[2]
        out[1] = 224f + 481.40f * orb[1] / orb[2]
        out[2] = ORB_CZ / orb[2]
        return true
    }

    /**
     * Where orb [k] is drawn at frame [f]: on its ring, but for the deep blue one as it goes into the
     * Browser (from where it broke free it keeps its heading and speeds up, as the BIOS's flies off
     * the screen) and as it comes back (from the lower left, closing on its place as a spring settles).
     */
    private fun orbScreen(k: Int, f: Float, out: FloatArray): Boolean {
        if (k == LEAVER && leaveAt >= 0f && f >= releaseAt) {
            val s = f - releaseAt
            val boost = LEAVE_BOOST * (s - LEAVE_TAU * (1f - exp(-s / LEAVE_TAU)))
            out[0] = relX + relVx * s + relUx * boost
            out[1] = relY + relVy * s + relUy * boost
            out[2] = relSize
            return true
        }
        if (!ringScreen(k, f, out)) return false
        if (k == LEAVER && arriveAt >= 0f && f >= arriveAt) {
            val s = (f - arriveAt) / BACK_TAU
            val left = (1f + s) * exp(-s)
            out[0] += backOx * left
            out[1] += backOy * left
        }
        return true
    }

    /** Orb [k]'s colour at frame [f], on the GS scale. */
    private fun orbColour(k: Int, f: Float, out: FloatArray) {
        fun mix(a: FloatArray, b: FloatArray, x: Float) { for (c in 0..2) out[c] = a[c] + (b[c] - a[c]) * x }
        when {
            // The one that leaves goes back to its own deep blue as it flies.
            leaveAt >= 0f -> if (k == LEAVER) mix(MENU_BLUE, pureColour[k], ((f - leaveAt - LEAVE_TEXT) / 128f).coerceIn(0f, 1f)) else MENU_BLUE.copyInto(out)
            arriveAt >= 0f -> mix(pureColour[k], MENU_BLUE, ((f - arriveAt) / 128f).coerceIn(0f, 1f))
            else -> mix(pureColour[k], MENU_BLUE, ((f - BLUE_F) / 128f).coerceIn(0f, 1f))
        }
    }

    /** How far the orbs have come up (0..1): over frames 420-464 at the boot, 36 frames back from the Browser. */
    private fun orbsUp(f: Float): Float = when {
        leaveAt >= 0f -> if (f - leaveAt < LEAVE_ORBS) 1f else 0f
        arriveAt >= 0f -> ((f - arriveAt) / BACK_ALPHA).coerceIn(0f, 1f)
        else -> ((f - ORBS_F) / (ORBS_FULL_F - ORBS_F)).coerceIn(0f, 1f)
    }

    private val orbP = FloatArray(3)
    private val orbC = FloatArray(3)
    private val trailC = FloatArray(3)

    /**
     * The orbs as the menu draws them, orb by orb as the BIOS does, each into the frame and then into
     * the copy System Configuration's glass looks through. An orb's trail of 49 points (now, then
     * every third frame back) is added to what is there: the BIOS draws it antialiased, and the GS
     * blends such lines by their coverage, so a trail lays its light over the room, the orbs drawn
     * before it and the other trails. Such a line never writes the depth (its coverage is never
     * whole), so where trails cross or run together, as the seven do when the orbs bunch, every one
     * of them adds its light: the deep blue band the BIOS shows. Each orb's soft glow (TEXOCRBL, its
     * colour at alpha 60) and white heart (TEXOCRLE, 0.15 of the glow across) are added after in the
     * GS's whole steps; in the copy the glow is at full alpha and the heart twice as bright. Trails
     * are lines a console pixel wide, however sharp the scene is drawn, softened with the room after.
     */
    private fun orbs(f: Float, frame: Ps2Gl.Target, copy: Ps2Gl.Target) {
        val on = orbsUp(f)
        if (on <= 0f) return
        // The trail's points after the live one are kept every third frame, from when the orbs came:
        // [count] of them so far, 48 at most.
        val kept = 3f * floor((f - 1f) / 3f)
        val from = if (arriveAt >= 0f) arriveAt else TRAIL_F
        val count = if (kept < from) 0 else min(TRAIL_KEPT, (floor((kept - from) / 3f) + 1f).toInt())
        // Each point fades with its place along the trail, 1 - i / fade, the fade 128/147 of the
        // trail's points: a full trail (49) is gone 42.7 points back, a young one sooner, so a trail
        // that has only just begun fades out short of where its orb came from, as the BIOS's do.
        val fade = 128f / 147f * (count + 1)
        val p = orbP; val col = orbC; val pc = trailC
        for (k in 0 until 7) {
            orbColour(k, f, col)
            for (intoCopy in FRAME_THEN_COPY) {
                (if (intoCopy) copy else frame).bind()
                var lx = 0f; var ly = 0f
                for (i in 0..count) {
                    val fi = if (i == 0) f else kept - 3f * (i - 1)
                    if (!orbScreen(k, fi, p)) break
                    if (i > 0) {
                        // Red as (1 - x)^4, green (1 - x)^2, blue and the alpha (from 64) straight down,
                        // of the colour the orb had when the point was laid down (the BIOS keeps it
                        // with the point); a segment takes its older point's colour, as the BIOS's
                        // flat-shaded lines do. The alpha is what the frame keeps (the glass lays the
                        // copy on by it), never above half.
                        val fx = (1f - i / fade).coerceAtLeast(0f)
                        if (fx <= 0f) break
                        orbColour(k, fi, pc)
                        val cr = floor(pc[0] * fx * fx * fx * fx); val cg = floor(pc[1] * fx * fx); val cb = floor(pc[2] * fx)
                        val ca = floor(64f * fx)
                        gl.gline(lx, ly, 0f, p[0], p[1], 0f, cr, cg, cb, ca)
                    }
                    lx = p[0]; ly = p[1]
                }
                gl.gflush(0, Ps2Gl.Gs.ADD_COVER)
                if (!orbScreen(k, f, p)) continue
                val s = p[2]; val x = p[0]; val y = p[1]
                val glow = 31.5f * s
                gl.sprite(x - glow, y - glow, x + glow, y + glow, 0f, 0f, 1f, 1f, col[0], col[1], col[2], (if (intoCopy) 128f else 60f) * on)
                gl.flush(softDisc, Ps2Gl.Blend.ADD_GS)
                val heart = 4.725f * s
                val c = if (intoCopy) 255f else 128f
                gl.sprite(x - heart, y - heart, x + heart, y + heart, 0f, 0f, 1f, 1f, c, c, c, 128f * on)
                gl.flush(hardDisc, Ps2Gl.Blend.ADD_GS)
            }
        }
    }

    // ---- System Configuration's room ----

    private val sysRoom = bios?.let { Ps2SysRoom(gl, it) }
    private val towers = bios?.let { runCatching { Ps2Towers(gl, it) }.getOrNull() }
    private val cardStage = bios?.let { runCatching { Ps2CardStage(gl, it) }.getOrNull() }
    private val cdStage = bios?.let { runCatching { Ps2CdStage(gl, it) }.getOrNull() }

    /**
     * The Browser's memory cards, drawn here in 3D as the BIOS draws them, at rest and flown into or
     * back out of ([Ps2CardStage]); the Browser's names, hints and orb stay over them.
     */
    fun cards(w: Int, h: Int, scale: Float): Boolean {
        draws++
        prepare(w, h, scale)
        val room = sysRoom
        val stage = cardStage
        if (room == null || stage == null || !stage.ready) { present(null, w, h); return false }
        val now = System.nanoTime()
        val opening = Ps2Room.cardOpenAt.let { if (it == 0L) -1f else Ps2Room.flightFrames(it, now) }
        val closing = Ps2Room.cardCloseAt.let { if (it == 0L) -1f else Ps2Room.flightFrames(it, now) }
        stage.draw(room.frame, Ps2Room.cardXs, Ps2Room.cardYs, Ps2Room.cardSize, Ps2Room.cardChosen, opening, closing, Ps2Room.roomColour)
        present(room.frame, w, h)
        return true
    }
    /** The CD Player's room and its tracks' cubes ([Ps2CdStage]), under its Compose screen. */
    /** The CD Player's room and cubes; false when the stage could not draw them (nothing of the BIOS's). */
    fun cd(w: Int, h: Int, scale: Float): Boolean {
        draws++
        prepare(w, h, scale)
        val room = sysRoom
        val stage = cdStage
        if (room == null || stage == null || !stage.ready) { present(null, w, h); return false }
        stage.draw(room.frame)
        present(room.frame, w, h)
        return true
    }
    private var roomEnteredAt = 0f
    private var roomToken = Ps2Room.entryToken
    /** When the way out to the main menu started (the scene's clock), or -1. */
    private var exitAt = -1f
    /** Frames drawn, of any screen, and the one System Configuration's room was last drawn in. */
    private var draws = 0L
    private var roomDrawn = -10L

    /** How blue each cube place is, easing as the focus moves (the BIOS fades it in about 0.2 s). */
    private val slotBlue = FloatArray(ROOM_SLOTS)

    /**
     * System Configuration's room as the BIOS draws it behind its text ([Ps2SysRoom]), timed by the
     * frame counter from PS2 Mode's boot as the BIOS's is from its own, showing the device's clock.
     * Opened from the main menu it comes up as the BIOS's does: the menu's darkened tunnel brightens
     * and its veil clears while the rods show through, then the cubes grow in their places.
     */
    fun room(t: Float, dt: Float, w: Int, h: Int, scale: Float) {
        draws++
        prepare(w, h, scale)
        val f = t * FIELDS
        lastF = f
        syncClock(f)
        leaveAt = -1f
        arriveAt = -1f
        val room = sysRoom
        // Drawn again after other screens, not on from the frame before: a new showing, any way out
        // played before it over.
        val fresh = roomDrawn != draws - 1
        roomDrawn = draws
        // The entry plays when the room is opened from the main menu, not each time it is drawn again.
        if (roomToken != Ps2Room.entryToken) { roomToken = Ps2Room.entryToken; roomEnteredAt = t; exitAt = -1f }
        val leaving = Ps2Room.exiting
        if (fresh && !leaving) exitAt = -1f
        // Out to the main menu: the entry backwards, its frames counted down to 0, the clock's music
        // stopped as it starts; else the entry's frames counted up from when it opened. Once started,
        // the way out holds its end until the room is shown anew: the lists let go of it a frame
        // before this scene is told to draw the main menu, and that frame showed the whole room again
        // (its music starting) between the way out and the menu.
        val e = if (leaving || exitAt >= 0f) {
            if (exitAt < 0f) exitAt = t
            val x = (t - exitAt) * FIELDS
            if (leaving && x >= Ps2Room.EXIT) Ps2Room.exitDone = true
            (Ps2Room.EXIT - x).coerceAtLeast(0f)
        } else {
            // The main menu's music goes on through System Configuration, as on the console: going
            // between them never starts it again (only coming back from the Browser does).
            if (ok) Ps2Music.play(Ps2Music.Theme.MENU)
            (t - roomEnteredAt) * FIELDS
        }
        if (room != null) {
            val count = Ps2Room.count.coerceAtLeast(1)
            val focus = Ps2Room.focus.coerceIn(0, count - 1)
            // The five cubes stand for the five items the BIOS lists; a longer list lights them in
            // turn as it is walked, the sixth item on the first cube again.
            val lit = focus % ROOM_SLOTS
            for (i in 0 until ROOM_SLOTS) {
                val want = if (i == lit) 1f else 0f
                slotBlue[i] += (want - slotBlue[i]) * min(1f, dt / 0.08f)
            }
            Ps2Room.roomFrames = e
            stage.tunnel = true
            stage.rods = true
            stage.black = 0f
            stage.lift = min(0f, -40f * (1f - e / Ps2Room.LIFT_TO))
            stage.veil = max(0f, 128f * (1f - e / Ps2Room.VEIL_TO))
            val grow = ((e - Ps2Room.CUBES_FROM) / (Ps2Room.CUBES_TO - Ps2Room.CUBES_FROM)).coerceIn(0f, 1f)
            stage.cubes = if (grow > 0f) min(ROOM_SLOTS, count) else 0
            for (i in 0 until ROOM_SLOTS) {
                stage.blue[i] = slotBlue[i]
                stage.cubeScale[i] = grow
                stage.cubeShift[i * 2] = 0f; stage.cubeShift[i * 2 + 1] = 0f
            }
            stage.focus = lit
            room.draw(f, clockNow(), stage) { fr, cp -> orbs(f, fr, cp) }
            room.frame.bind()
            // The bars above and below the room, across the whole frame; Full Screen keeps the room
            // running on under the top bar and the hints instead.
            if (!Ps2Aspect.full) {
                gl.sprite(gl.left, 0f, gl.left + gl.frameW, 52f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
                gl.sprite(gl.left, 392f, gl.left + gl.frameW, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
            }
            gl.flush(0, Ps2Gl.Blend.OPAQUE)
        }
        present(room?.frame, w, h)
    }

    // ---- the main menu ----

    private fun menu() {
        val f = font ?: return
        val hints = ArrayList<Triple<Ps2Button, Float, Float>>()
        fun hint(b: Ps2Button, label: String, x: Float) {
            f.draw(gl, label, x + 28f, 394f, 96f, 96f, 96f, 128f, 0.8f)
            hints += Triple(b, x, x + 28f + f.width(label, 0.8f))
        }
        if (exitMenu) {
            exitRows(f)
            hint(Ps2Button.CROSS, "Enter", 213f)
            hint(Ps2Button.CIRCLE, "Back", 357f)
        } else {
            for ((i, s) in MENU_ROWS.withIndex()) {
                val w = f.width(s)
                val y = 188f + 32f * i
                if (i == selection) f.draw(gl, s, 432f - w / 2f, y, 30f, 110f, 156f, 128f)
                else f.draw(gl, s, 432f - w / 2f, y, 44f, 44f, 44f, 128f)
            }
            // The console's two hints, with Circle between them so a touch screen always has a way out.
            hint(Ps2Button.CROSS, "Enter", 213f)
            hint(Ps2Button.CIRCLE, "Exit", 357f)
            hint(Ps2Button.TRIANGLE, "Version", 501f)
        }
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
        // The button glyphs from the BIOS's own sheet (TEXCMARU: Square, Triangle / Cross, Circle).
        for ((b, x, _) in hints) {
            val (u, v) = when (b) {
                Ps2Button.SQUARE -> 0f to 0f
                Ps2Button.TRIANGLE -> 0.5f to 0f
                Ps2Button.CROSS -> 0f to 0.5f
                else -> 0.5f to 0.5f
            }
            gl.sprite(x, 400f, x + 25f, 424f, u, v, u + 0.5f, v + 0.5f, 128f, 128f, 128f, 128f)
        }
        gl.flush(buttons, Ps2Gl.Blend.ALPHA)
        shownHints = hints
    }

    /** Circle's way out, where the menu's rows were and drawn as they are: the chosen row in cyan. */
    private fun exitRows(f: Ps2Font) {
        for ((i, s) in EXIT_ROWS.withIndex()) {
            val x = 432f - f.width(s) / 2f
            val y = EXIT_TOP + EXIT_PITCH * i
            if (i == exitChoice) f.draw(gl, s, x, y, 30f, 110f, 156f, 128f) else f.draw(gl, s, x, y, 44f, 44f, 44f, 128f)
        }
    }

    /** Leaves PS2 Mode, closes the app, or goes back to the menu, as [EXIT_ROWS] lists them. */
    private fun chooseExit(row: Int) {
        exitMenu = false
        when (row) {
            EXIT_MODE -> { Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE); onExit() }
            EXIT_APP -> { Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE); onClose() }
            else -> Ps2Sounds.play(Ps2Sounds.Sfx.CANCEL)
        }
    }

    private companion object {
        /** Circle's way out on the main menu: leave PS2 Mode, close the app, or not. */
        val EXIT_ROWS = arrayOf("Exit PS2 Mode", "Close ARMSX2", "Cancel")
        const val EXIT_MODE = 0
        const val EXIT_APP = 1
        const val EXIT_CANCEL = 2
        const val EXIT_TOP = 172f
        const val EXIT_PITCH = 32f
        const val FOG_IN = 0.9f
        const val TITLE_IN = 1.68f
        const val TITLE_OUT = 3.22f
        const val TITLE_FADE = 0.47f
        const val BLACK_FROM = 6.45f
        const val BLACK_TO = 7.0f

        /**
         * The menu's schedule in BIOS frames: the orbs come up over 420-464 with their trails from
         * 432; black over them clears a level a frame from 426; their colours turn blue over 426-554;
         * the menu, its tunnel and its veil show from 555.
         */
        const val ORBS_F = 420f
        const val ORBS_FULL_F = 464f
        const val TRAIL_F = 432f
        const val BLACK_F = 426f
        /** How long the menu's tunnel takes to fade to black when System Configuration hands back (seconds). */
        const val REST_FADE_S = 0.5f
        const val BLUE_F = 426f
        const val MENU_F = 555f
        /** A trail's kept points behind the live one, at most (49 points, 48 lines). */
        const val TRAIL_KEPT = 48

        /** The main menu's two rows, and an orb drawn into the frame and then into the copy. */
        val MENU_ROWS = arrayOf("Browser", "System Configuration")
        val FRAME_THEN_COPY = booleanArrayOf(false, true)

        /** The menu's blue, which every orb settles to. */
        val MENU_BLUE = floatArrayOf(48f, 98f, 128f)

        /**
         * Going into the Browser, in frames from the press, as the BIOS runs it: the menu's words go
         * at 2 and its room at 4; the deep blue orb ([LEAVER]) breaks from the ring the first frame
         * after 40 it heads left (90 at the latest) and speeds up along its heading by up to 1.7 frame
         * pixels a frame, a step of e every 16 frames; the rest circle on until 132; the Browser
         * opens at 134.
         */
        const val LEAVE_TEXT = 2f
        const val LEAVE_ROOM = 4f
        const val LEAVE_FREE = 40f
        const val LEAVE_LATEST = 90f
        const val LEAVE_BOOST = 1.7f
        const val LEAVE_TAU = 16f
        const val LEAVE_ORBS = 132f
        const val LEAVE_OPEN = 134f
        const val LEAVER = 0

        /**
         * Back from the Browser, in frames: the orbs come in from 1.95 times as deep (closing a step
         * of e every 30 frames) and come up over 36; the black clears a level a frame and the menu
         * shows after 128. The deep blue orb flies in from the lower left, from (40, 402).
         */
        const val BACK_DEPTH = 0.95f
        const val BACK_DEPTH_TAU = 30f
        const val BACK_ALPHA = 36f
        const val BACK_MENU = 128f
        const val BACK_FROM_X = 40f
        const val BACK_FROM_Y = 402f
        const val BACK_TAU = 20f

        const val TAU = 6.2831855f
        const val DEG = 0.017453292f

        /** The console's pixels are not square: a frame pixel is this much shorter than it is wide. */
        const val ASPECT = 0.926f

        /** Fog planes: the farthest's depth, the spacing, their shared centre, texel offsets and drift. */
        const val FOG_FAR = 0.01907f
        const val FOG_STEP = 0.000818f
        const val FOG_X = -0.986f
        const val FOG_Y = -0.477f
        val FOG_U = floatArrayOf(30.79f, 29.75f, 28.89f, 28.20f, 27.68f, 27.33f)
        val FOG_DRIFT = floatArrayOf(-2.685f, -4.987f, -6.905f, -8.439f, -9.590f, -10.357f)

        /** A quad's corners (a 2 x 2 grid) as two triangles. */
        val STRIP = intArrayOf(0, 1, 2, 1, 2, 3)

        /** Each cube face's corners as a 2 x 2 grid (corner bits: 4 = +x, 2 = +y, 1 = +z), faces -x, +x, -y, +y, -z, +z. */
        val CUBE_FACE_CORNERS = arrayOf(
            intArrayOf(0, 1, 2, 3), intArrayOf(4, 5, 6, 7),
            intArrayOf(0, 1, 4, 5), intArrayOf(2, 3, 6, 7),
            intArrayOf(0, 2, 4, 6), intArrayOf(1, 3, 5, 7),
        )

        /**
         * The boot's five cubes as the real BIOS places them (half an edge = 1): centre in the scene
         * (the camera's space at frame 78), the rotation vector of their pose then, and their spin
         * a frame (radians, about an axis fixed in the scene).
         */
        val BOOT_CUBES = arrayOf(
            floatArrayOf(7.1975f, 0.3382f, 26.8407f, -2.37568f, 1.96386f, 0.60242f, -0.0022071f, -0.0032583f, -0.0000283f),
            floatArrayOf(-1.9691f, -2.0050f, 21.3078f, -0.02263f, 0.99514f, 0.40956f, -0.0038305f, 0.0020518f, 0.0002993f),
            floatArrayOf(6.1240f, -5.8833f, 20.6767f, 1.13730f, 0.40922f, 0.79349f, 0.0054725f, -0.0010235f, 0.0014431f),
            floatArrayOf(-8.0944f, -4.0565f, 19.7912f, -2.29832f, 1.55080f, 0.54820f, 0.0043531f, -0.0007983f, 0.0033700f),
            floatArrayOf(-5.8945f, 4.9788f, 18.8256f, -0.20151f, -0.00232f, 1.45309f, 0.0027578f, 0.0029349f, 0.0033439f),
        )

        /** The lights show from frame 54 with the rest of the scene; their paths are measured every 12 frames from 78. */
        const val LIGHTS_F = 54f
        const val LIGHT_FROM = 78f
        const val LIGHT_STEP = 12f
        /** Their colours: green, magenta, red, blue. */
        val LIGHT_COLOURS = arrayOf(floatArrayOf(16f, 64f, 0f), floatArrayOf(64f, 16f, 32f), floatArrayOf(64f, 0f, 0f), floatArrayOf(32f, 16f, 64f))
        /** The four layers of a light, oldest first: the glow's alpha and the white heart's. */
        val GLOW_ALPHA = floatArrayOf(4f, 9f, 14f, 19f)
        val HEART_ALPHA = floatArrayOf(2f, 4f, 7f, 9f)
        /** Each light's path: x, y (frame pixels) and glow width every 12 frames from frame 78, as the real BIOS draws them. */
        val LIGHT_PATHS = arrayOf(
            floatArrayOf(181.50f, 279.62f, 29.38f, 168.44f, 280.56f, 29.62f, 157.53f, 280.94f, 29.81f, 149.12f, 280.56f, 30.00f, 143.56f, 279.69f, 30.00f, 141.00f, 278.25f, 30.00f, 141.59f, 276.38f, 29.81f, 145.28f, 274.25f, 29.56f, 152.09f, 271.81f, 29.31f, 161.75f, 269.31f, 29.62f, 174.03f, 266.75f, 29.81f, 188.66f, 264.31f, 29.94f, 205.12f, 262.00f, 30.00f, 223.16f, 260.00f, 29.94f, 242.28f, 258.31f, 29.94f, 262.06f, 256.94f, 29.88f, 282.19f, 255.88f, 29.75f, 302.31f, 255.19f, 29.62f, 322.09f, 254.94f, 29.56f, 341.19f, 255.19f, 29.62f, 359.47f, 257.50f, 30.94f, 377.62f, 263.50f, 33.62f, 396.06f, 275.38f, 37.75f, 414.94f, 296.06f, 43.75f, 433.78f, 330.62f, 52.44f, 451.59f, 389.94f, 65.56f, 464.19f, 457.69f, 83.38f),
            floatArrayOf(416.47f, 203.12f, 21.94f, 409.69f, 201.50f, 22.12f, 401.28f, 199.81f, 22.31f, 391.25f, 197.94f, 22.50f, 379.66f, 195.81f, 22.81f, 366.53f, 193.31f, 23.19f, 351.91f, 190.50f, 23.56f, 336.00f, 187.25f, 24.00f, 318.84f, 183.56f, 24.56f, 300.66f, 179.38f, 25.69f, 281.72f, 174.75f, 26.81f, 262.31f, 169.69f, 28.00f, 242.81f, 164.19f, 29.25f, 223.69f, 158.38f, 30.50f, 205.34f, 152.31f, 31.81f, 188.41f, 146.06f, 33.06f, 173.38f, 139.94f, 34.38f, 160.84f, 134.06f, 35.56f, 151.31f, 128.69f, 36.75f, 144.84f, 122.81f, 38.06f, 140.31f, 110.56f, 41.12f, 138.06f, 90.06f, 46.50f, 139.06f, 58.94f, 55.00f, 145.41f, 12.38f, 68.31f),
            floatArrayOf(322.25f, 176.62f, 24.88f, 339.06f, 179.62f, 24.25f, 354.84f, 183.06f, 23.56f, 369.38f, 187.00f, 23.00f, 382.44f, 191.25f, 22.50f, 393.94f, 195.81f, 22.00f, 403.78f, 200.75f, 21.56f, 411.84f, 205.81f, 21.19f, 418.06f, 211.06f, 21.00f, 422.44f, 216.44f, 21.25f, 424.91f, 221.88f, 21.56f, 425.44f, 227.44f, 22.00f, 423.97f, 232.88f, 22.44f, 420.50f, 238.38f, 23.00f, 415.03f, 243.81f, 23.69f, 407.50f, 249.06f, 24.38f, 397.84f, 254.12f, 25.19f, 386.12f, 259.00f, 26.12f, 372.31f, 263.62f, 27.25f, 356.31f, 268.31f, 28.62f, 337.03f, 274.00f, 31.44f, 312.62f, 279.62f, 36.00f, 280.09f, 283.50f, 43.19f, 234.12f, 282.44f, 54.50f, 162.44f, 269.69f, 73.88f, 23.72f, 224.62f, 114.94f),
            floatArrayOf(217.94f, 323.94f, 29.88f, 209.53f, 326.25f, 30.06f, 204.28f, 327.31f, 30.19f, 202.47f, 327.00f, 30.06f, 204.22f, 325.50f, 29.81f, 209.47f, 322.81f, 29.44f, 217.97f, 319.25f, 28.94f, 229.31f, 314.81f, 28.25f, 242.94f, 310.00f, 27.62f, 258.31f, 304.81f, 27.50f, 274.78f, 299.50f, 27.31f, 291.84f, 294.12f, 27.06f, 308.97f, 288.88f, 26.81f, 325.72f, 283.81f, 26.56f, 341.72f, 278.94f, 26.31f, 356.62f, 274.38f, 26.12f, 370.25f, 270.00f, 26.00f, 382.44f, 265.75f, 25.88f, 393.06f, 261.62f, 25.88f, 402.06f, 258.00f, 26.12f, 410.22f, 257.06f, 27.44f, 418.09f, 259.50f, 30.06f, 426.16f, 265.94f, 34.06f, 434.94f, 277.19f, 40.00f, 445.56f, 295.38f, 48.62f, 460.97f, 325.38f, 62.31f, 491.56f, 383.31f, 87.88f),
        )

        /** System Configuration's five cube places. */
        const val ROOM_SLOTS = 5

        /** The console's fields a second: the BIOS's frame counter's rate. */
        const val FIELDS = 59.94f

        /**
         * The orbs' ring in the console's camera space: its centre (the clock's hub), and the camera's
         * turn of the clock's face (the BIOS's camera, libvu0's: x by 0.031 then y by 0.145; this is
         * that turn's inverse, row by row). The ring flips by 1100 minute hands; the seconds hand it
         * flips by is eased (a tenth of the way a frame) and read a frame late, 1.015 degrees behind.
         * The radius eases a 200th of the way a frame from frame 420.
         */
        const val ORB_CX = -10.4411f
        const val ORB_CY = -0.2276f
        const val ORB_CZ = 102.9865f
        val CAM: DoubleArray = run {
            val c = kotlin.math.cos(0.031); val s = kotlin.math.sin(0.031)
            val cb = kotlin.math.cos(0.145); val sb = kotlin.math.sin(0.145)
            doubleArrayOf(cb, 0.0, -sb, sb * s, c, cb * s, sb * c, -s, cb * c)
        }
        const val MINUTE_FLIP = 1100.0
        const val SECONDS_LAG = 1.015 * PI / 180.0
        const val RING_EASE_F = 420f
        const val RING_EASE = 0.995


        /** Rotation by [angle] about the unit [axis], row-major. */
        fun rotation(axis: FloatArray, angle: Float): FloatArray {
            val x = axis[0]; val y = axis[1]; val z = axis[2]
            val c = cos(angle); val s = sin(angle); val k = 1f - c
            return floatArrayOf(
                c + x * x * k, x * y * k - z * s, x * z * k + y * s,
                y * x * k + z * s, c + y * y * k, y * z * k - x * s,
                z * x * k - y * s, z * y * k + x * s, c + z * z * k,
            )
        }
    }
}
