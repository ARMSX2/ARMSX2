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
import android.view.MotionEvent
import android.view.TextureView
import java.io.File
import java.util.concurrent.locks.LockSupport
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.min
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
class Ps2View(context: Context, private val biosFile: File?, private val onExit: () -> Unit, private val onOpen: (Int) -> Unit) :
    TextureView(context), TextureView.SurfaceTextureListener {
    private var thread: RenderThread? = null

    init {
        surfaceTextureListener = this
        isOpaque = true
    }

    override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) {
        thread = RenderThread(st, w, h).also { it.paused = windowVisibility != VISIBLE; it.start() }
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        thread?.paused = visibility != VISIBLE
    }

    override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) { thread?.resize(w, h) }

    override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
        thread?.finish(); thread = null
        return true
    }

    override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}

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
        return Pair((x - vx) / vw * 640f, (y - top) / vh * 448f)
    }

    private inner class RenderThread(private val st: SurfaceTexture, @Volatile private var w: Int, @Volatile private var h: Int) : Thread("ps2-gl") {
        @Volatile private var running = true
        @Volatile private var sizeDirty = true
        @Volatile var paused = false
            set(v) { field = v; LockSupport.unpark(this) }
        private val taps = java.util.concurrent.ConcurrentLinkedQueue<Pair<Float, Float>>()

        private var display: EGLDisplay = EGL14.EGL_NO_DISPLAY
        private var ctx: EGLContext = EGL14.EGL_NO_CONTEXT
        private var surface: EGLSurface = EGL14.EGL_NO_SURFACE

        private val gl = Ps2Gl()
        private var scene: Ps2Scene? = null

        fun resize(nw: Int, nh: Int) { w = nw; h = nh; sizeDirty = true }
        fun finish() { running = false; LockSupport.unpark(this); runCatching { join(500) } }
        fun tap(x: Float, y: Float) { taps.add(Pair(x, y)) }

        override fun run() {
            if (!initEgl()) { Log.w(TAG, "EGL init failed"); return }
            runCatching {
                gl.init()
                val bios = biosFile?.let { Ps2Bios.open(it) }
                scene = Ps2Scene(gl, bios, onExit = { post { onExit() } }, onOpen = { i -> post { onOpen(i) } })
            }.onFailure { Log.w(TAG, "PS2 Mode init failed", it) }
            var last = System.nanoTime()
            var clock = 0.0
            while (running) {
                if (paused) {
                    scene?.pauseAudio(true)
                    LockSupport.park(this)
                    last = System.nanoTime()
                    scene?.pauseAudio(false)
                    continue
                }
                val start = System.nanoTime()
                val dt = ((start - last) / 1e9).coerceIn(0.0, 0.1)
                last = start
                // System Configuration stands in its room, drawn here under its text; PS2 Mode's
                // other screens cover the main menu while they are open: nothing to draw.
                val kind = Ps2Room.kind
                if (kind != Ps2Room.Kind.NONE && !Ps2Ui.panelOpen()) {
                    clock += dt
                    runCatching {
                        val s = scene
                        when {
                            s == null -> blank()
                            kind == Ps2Room.Kind.SYSCONF -> s.room(clock.toFloat(), dt.toFloat(), w, h)
                            else -> s.orbScreen(clock.toFloat(), w, h)
                        }
                    }.onFailure { Log.w(TAG, "room", it) }
                    if (!EGL14.eglSwapBuffers(display, surface)) running = false
                    val left = 16L - (System.nanoTime() - start) / 1_000_000L
                    if (left > 1) runCatching { sleep(left) }
                    continue
                }
                if (Ps2Ui.takesPad() || Ps2Ui.panelOpen()) {
                    runCatching { sleep(50) }
                    continue
                }
                clock += dt
                while (true) { val b = Ps2Input.poll() ?: break; scene?.press(b) }
                while (true) { val t = taps.poll() ?: break; scene?.tap(t.first, t.second) }
                runCatching { scene?.frame(clock.toFloat(), dt.toFloat(), w, h) ?: blank() }
                    .onFailure { Log.w(TAG, "frame", it) }
                if (!EGL14.eglSwapBuffers(display, surface)) running = false
                // The console runs at 60; the scene is drawn at the panel's rate up to that.
                val left = 16L - (System.nanoTime() - start) / 1_000_000L
                if (left > 1) runCatching { sleep(left) }
            }
            scene?.release()
            teardown()
        }

        private fun blank() {
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
            GLES30.glViewport(0, 0, w, h)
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
                EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
                if (surface != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(display, surface)
                if (ctx != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(display, ctx)
                EGL14.eglTerminate(display)
            }
            display = EGL14.EGL_NO_DISPLAY; ctx = EGL14.EGL_NO_CONTEXT; surface = EGL14.EGL_NO_SURFACE
        }
    }

    internal companion object {
        const val TAG = "Ps2View"
        /** Frame pixels a finger moves before a touch counts as a drag, and per row it steps. */
        const val TOUCH_SLOP = 12f
        const val DRAG_STEP = 40f

        /** The 4:3 frame centred in a w x h surface, GL viewport terms {x, y, width, height}. */
        fun letterbox(w: Int, h: Int): IntArray {
            val aspect = 4f / 3f
            return if (w.toFloat() / h > aspect) {
                val vw = (h * aspect).toInt()
                intArrayOf((w - vw) / 2, 0, vw, h)
            } else {
                val vh = (w / aspect).toInt()
                intArrayOf(0, (h - vh) / 2, w, vh)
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
 * ring that flips about the horizontal axis; the menu itself appears at 9.25 s.
 */
internal class Ps2Scene(private val gl: Ps2Gl, bios: Ps2Bios?, private val onExit: () -> Unit, private val onOpen: (Int) -> Unit) {
    private val ok = bios != null
    private val fog = IntArray(3)
    private var stone = 0
    private var softDisc = 0
    private var hardDisc = 0
    private var buttons = 0
    private var fontTex = 0
    private var font: Ps2Font? = null
    private val target = Ps2Gl.Target(640, 448)
    private val scratch = Ps2Gl.Target(640, 448)
    private val small = Ps2Gl.Target(320, 150)

    @Volatile private var music: ShortArray? = null
    private var musicTrack: AudioTrack? = null
    private var musicStarted = false

    private var selection = 0
    private var confirming = false
    private var confirmYes = false
    private var exitAt = -1f
    private var lastTime = 0f

    /** The boot camera's roll for the frame being drawn. */
    private var rc = 1f
    private var rs = 0f

    init {
        if (bios != null) {
            fun tex(name: String, repeat: Boolean = false) = bios.texture(name)?.let { gl.texture(it, repeat = repeat) } ?: 0
            fog[0] = tex("TEXOFOG4", true); fog[1] = tex("TEXOFOG2", true); fog[2] = tex("TEXOFOG1", true)
            stone = tex("TEXOREF"); softDisc = tex("TEXOCRBL"); hardDisc = tex("TEXOCRLE")
            buttons = tex("TEXCMARU")
            bios.asciiFont()?.let { sheet -> fontTex = gl.texture(sheet); font = Ps2Font(sheet) }
            Thread({
                runCatching {
                    val hd = bios.resource("SNDIMAGE", "SNDBOOTH"); val bd = bios.resource("SNDIMAGE", "SNDBOOTB")
                    val sq = bios.resource("SNDIMAGE", "SNDBOOTS")
                    if (hd != null && bd != null && sq != null) music = Ps2Sound.renderSequence(hd, bd, sq)
                }.onFailure { Log.w(Ps2View.TAG, "boot music", it) }
            }, "ps2-sound").start()
        }
    }

    fun press(b: Ps2Button) {
        if (lastTime < MENU_AT) return
        if (confirming) {
            when (b) {
                Ps2Button.LEFT, Ps2Button.RIGHT, Ps2Button.UP, Ps2Button.DOWN -> confirmYes = !confirmYes
                Ps2Button.CROSS -> { confirming = false; if (confirmYes) exitAt = lastTime }
                Ps2Button.CIRCLE -> confirming = false
                else -> {}
            }
            return
        }
        when (b) {
            Ps2Button.UP, Ps2Button.DOWN -> selection = 1 - selection
            Ps2Button.CROSS -> onOpen(selection)
            Ps2Button.TRIANGLE -> onOpen(2)
            Ps2Button.CIRCLE -> { confirming = true; confirmYes = false }
            else -> {}
        }
    }

    /**
     * A tap: on a hint, that button; on a menu row, that row, opened; on a dialog choice, that
     * answer; anywhere else in a dialog, No.
     */
    fun tap(x: Float, y: Float) {
        if (lastTime < MENU_AT) return
        hintAt(x, y)?.let { press(it); return }
        if (confirming) {
            when {
                y in 244f..300f && x in 340f..432f -> { confirming = false; exitAt = lastTime }
                else -> confirming = false
            }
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
    }

    fun frame(t: Float, dt: Float, w: Int, h: Int) {
        lastTime = t
        if (!musicStarted && t >= FOG_IN) {
            music?.let { musicTrack = Ps2Sound.play(it); musicStarted = true }
            if (t > FOG_IN + 1f) musicStarted = true // never start it late
        }
        if (exitAt >= 0 && t - exitAt > 0.6f) { exitAt = -1f; onExit() }

        target.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        if (ok) {
            if (t >= FOG_IN && t < BLACK_TO) boot(t)
            if (t >= GATHER_FROM) { orbs(t); soften() }
        }

        // Present: the frame letterboxed 4:3, then the text and fades, which the console draws sharp.
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(0, 0, w, h)
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val (vx, vy, vw, vh) = Ps2View.letterbox(w, h)
        GLES30.glViewport(vx, vy, vw, vh)
        gl.blit(target, Ps2Gl.Blend.OPAQUE)
        if (!ok) return
        title(t)
        fade(t)
        if (t >= MENU_AT) menu()
        if (exitAt >= 0) {
            val k = ((t - exitAt) / 0.6f).coerceIn(0f, 1f)
            gl.sprite(0f, 0f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f * k)
            gl.flush(0, Ps2Gl.Blend.ALPHA)
        }
    }

    /**
     * The main menu's ring of orbs on black with no menu under it: Version Information, and PS2
     * Mode's other rows and pages, draw their text beside it.
     */
    fun orbScreen(t: Float, w: Int, h: Int) {
        lastTime = t
        target.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        if (ok) { orbs(t); soften() }
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(0, 0, w, h)
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val (vx, vy, vw, vh) = Ps2View.letterbox(w, h)
        GLES30.glViewport(vx, vy, vw, vh)
        gl.blit(target, Ps2Gl.Blend.OPAQUE)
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
        val c = travel(t)
        val roll = (-4.56f + 6957f * c) * DEG // the camera rolls as it flies
        rc = cos(roll); rs = sin(roll)
        fogPlanes(t, c)
        motes(t, c)
        cubes(t, c)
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
     * A drifting light: a soft coloured glow (TEXOCRBL) round a small white heart, trailing a line of
     * its last 1.3 s. Each sweeps slowly across the camera's space and keeps pace with the camera
     * until the rush, when the camera overtakes it.
     */
    private class Mote(
        val r: Float, val g: Float, val b: Float, val from: Float, val depth: Float,
        val x0: Float, val ax: Float, val wx: Float, val phx: Float,
        val y0: Float, val ay: Float, val wy: Float, val phy: Float, val lag: Float = 0f,
    )

    private val moteList = listOf(
        Mote(16f, 64f, 0f, 0.9f, 0.0095f, -0.2f, 1.45f, 0.55f, -2.56f, 0.32f, 0.12f, 0.5f, 0f),
        Mote(48f, 0f, 0f, 1.6f, 0.0118f, 0.75f, 0.55f, 0.7f, -2.6f, -0.1f, 0.35f, 0.7f, -1.2f),
        Mote(48f, 12f, 24f, 2.0f, 0.0108f, -0.35f, 1.15f, 0.5f, 1.6f, -0.4f, 0.15f, 0.6f, 0.5f),
        Mote(28f, 14f, 56f, 2.4f, 0.0100f, 0.1f, 1.1f, 0.45f, -2.6f, 0.45f, 0.4f, 0.45f, 1.6f),
        Mote(3f, 14f, 0f, 2.5f, 0.0095f, -0.2f, 1.45f, 0.55f, -2.56f, 0.32f, 0.12f, 0.5f, 0f, lag = 1.6f),
    )

    private fun moteX(m: Mote, t: Float) = m.x0 + m.ax * sin(m.wx * (t - m.lag) + m.phx)
    private fun moteY(m: Mote, t: Float) = m.y0 + m.ay * sin(m.wy * (t - m.lag) + m.phy)

    private fun motes(t: Float, c: Float) {
        val passed = max(0f, c - travel(5f))
        for (m in moteList) {
            if (t < m.from) continue
            val z = m.depth - passed
            if (z < 0.0012f) continue
            val on = ((t - m.from) / 0.4f).coerceIn(0f, 1f)
            var lx = px(moteX(m, t), moteY(m, t), z); var ly = py(moteX(m, t), moteY(m, t), z)
            for (i in 1..12) {
                val ti = max(m.from, t - i * 0.11f)
                val x = px(moteX(m, ti), moteY(m, ti), z); val y = py(moteX(m, ti), moteY(m, ti), z)
                val k = on * (1f - (i - 1) / 12f); val k2 = on * (1f - i / 12f)
                gl.line(lx, ly, x, y, m.r * k, m.g * k, m.b * k, 128f, m.r * k2, m.g * k2, m.b * k2, 128f)
                lx = x; ly = y
            }
        }
        gl.flush(0, Ps2Gl.Blend.ADD)
        for (m in moteList) {
            if (t < m.from) continue
            val z = m.depth - passed
            if (z < 0.0012f) continue
            val on = ((t - m.from) / 0.4f).coerceIn(0f, 1f)
            val x = px(moteX(m, t), moteY(m, t), z); val y = py(moteX(m, t), moteY(m, t), z)
            val gw = 0.13f / z; val gh = 0.118f / z
            gl.sprite(x - gw, y - gh, x + gw, y + gh, 0f, 0f, 1f, 1f, m.r, m.g, m.b, 46f * on)
            val cw = 0.04f / z; val ch = 0.037f / z
            gl.sprite(x - cw, y - ch, x + cw, y + ch, 0f, 0f, 1f, 1f, 128f, 128f, 128f, 22f * on)
        }
        gl.flush(softDisc, Ps2Gl.Blend.ADD)
    }

    /** A glass cube where the BIOS puts it: camera-space centre and depth, and how it turns. */
    private class Cube(val x: Float, val y: Float, val z: Float, ax: Float, ay: Float, az: Float, val spin: Float, val phase: Float) {
        val axis = sqrt(ax * ax + ay * ay + az * az).let { floatArrayOf(ax / it, ay / it, az / it) }
    }

    private val cubeList = listOf(
        Cube(1.986f, 0.265f, 0.01470f, 0.6f, 0.8f, 0.2f, 0.32f, 0.4f),
        Cube(-0.499f, -0.584f, 0.01188f, -0.3f, 0.9f, 0.4f, 0.27f, 1.9f),
        Cube(1.836f, -1.367f, 0.01115f, 0.9f, 0.2f, -0.4f, 0.24f, 0.9f),
        Cube(-2.071f, -1.223f, 0.01055f, 0.2f, 0.5f, 0.85f, 0.30f, 2.6f),
        Cube(-1.744f, 1.138f, 0.01013f, -0.7f, 0.4f, 0.6f, 0.26f, 1.3f),
    )

    private val cornerX = FloatArray(8)
    private val cornerY = FloatArray(8)
    private val faceN = Array(6) { FloatArray(3) }
    private val faceFront = BooleanArray(6)

    /**
     * The cubes are glass, as the BIOS draws them: the frame so far is copied, the far faces are
     * drawn into the copy looking through to the frame (each shifted along its normal and tinted a
     * little dark and blue), and the near faces are drawn into the frame looking through to the
     * copy. Every face also carries TEXOREF as a reflection map, faintly.
     */
    private fun cubes(t: Float, c: Float) {
        for (cube in cubeList) {
            val z = cube.z - c
            if (z < 0.0015f) continue
            if (!placeCube(cube, t, z)) continue
            scratch.bind()
            gl.blit(target, Ps2Gl.Blend.OPAQUE)
            cubeFaces(front = false, tex = true)
            gl.flush(target.tex, Ps2Gl.Blend.OPAQUE)
            cubeFaces(front = false, tex = false)
            gl.flush(stone, Ps2Gl.Blend.ADD_FIXED, fix = 42)
            target.bind()
            cubeFaces(front = true, tex = true)
            gl.flush(scratch.tex, Ps2Gl.Blend.OPAQUE)
            cubeFaces(front = true, tex = false)
            gl.flush(stone, Ps2Gl.Blend.ADD_FIXED, fix = 64)
        }
    }

    /** Projects [cube]'s corners and sorts its faces near and far; false if it is off the frame. */
    private fun placeCube(cube: Cube, t: Float, z: Float): Boolean {
        val m = rotation(cube.axis, cube.phase + cube.spin * t)
        var minX = 1e9f; var maxX = -1e9f; var minY = 1e9f; var maxY = -1e9f
        for (i in 0 until 8) {
            val lx = if (i and 1 != 0) CUBE_HALF else -CUBE_HALF
            val ly = if (i and 2 != 0) CUBE_HALF else -CUBE_HALF
            val lz = if (i and 4 != 0) CUBE_HALF else -CUBE_HALF
            val rx = m[0] * lx + m[1] * ly + m[2] * lz
            val ry = m[3] * lx + m[4] * ly + m[5] * lz
            val rz = m[6] * lx + m[7] * ly + m[8] * lz
            val d = z + rz / FOCAL
            cornerX[i] = px(cube.x + rx, cube.y + ry * ASPECT, d)
            cornerY[i] = py(cube.x + rx, cube.y + ry * ASPECT, d)
            minX = min(minX, cornerX[i]); maxX = max(maxX, cornerX[i]); minY = min(minY, cornerY[i]); maxY = max(maxY, cornerY[i])
        }
        if (maxX < 0f || minX > 640f || maxY < 0f || minY > 448f) return false
        for (f in 0 until 6) {
            val axis = f shr 1; val s = if (f and 1 == 0) -1f else 1f
            val n = faceN[f]
            n[0] = m[axis] * s; n[1] = m[3 + axis] * s; n[2] = m[6 + axis] * s
            // Facing the camera when the normal points back along the ray to the face's centre.
            val fx = cube.x / FOCAL + n[0] * CUBE_HALF / FOCAL
            val fy = cube.y / FOCAL + n[1] * CUBE_HALF / FOCAL
            val fz = z + n[2] * CUBE_HALF / FOCAL
            faceFront[f] = n[0] * fx + n[1] * fy + n[2] * fz < 0f
        }
        return true
    }

    /**
     * Queues the near or far faces: [tex] true for the look-through (screen position shifted 21
     * pixels against the normal), false for the TEXOREF reflection (normal-mapped).
     */
    private fun cubeFaces(front: Boolean, tex: Boolean) {
        for (f in 0 until 6) {
            if (faceFront[f] != front) continue
            val n = faceN[f]
            // The normal in the frame's terms, rolled with the camera.
            val nx = n[0] * rc - n[1] * rs
            val ny = n[0] * rs + n[1] * rc
            val light = 0.5f + 0.5f * (n[0] * LIGHT_X + n[1] * LIGHT_Y + n[2] * LIGHT_Z)
            val idx = FACES[f]
            for (k in STRIP) {
                val i = idx[k]
                val x = cornerX[i]; val y = cornerY[i]
                if (tex) {
                    val u = (x - 21f * nx) / 640f
                    val v = 1f - (y - 21f * ny) / 448f
                    if (front) gl.v(x, y, u, v, 128f, 128f, 128f, 128f)
                    else {
                        val tint = 106f + 13f * light
                        gl.v(x, y, u, v, tint, tint, 121f + 7f * light, 128f)
                    }
                } else {
                    val su = if (k and 1 != 0) 0.03f else -0.03f
                    val sv = if (k >= 2) 0.03f else -0.03f
                    val shade = if (front) 22f + 12f * light else 14f + 8f * light
                    gl.v(x, y, 0.5f + 0.47f * nx + su, 0.5f + 0.47f * ny + sv, shade, shade, shade * 1.12f, 128f)
                }
            }
        }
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
        f.draw(gl, text, 320f - w / 2f, 204f, 128f, 128f, 128f, 112f * a, 1f, spacing)
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
    }

    /** The boot fades to black after the rush. */
    private fun fade(t: Float) {
        val a = ((t - BLACK_FROM) / (BLACK_TO - BLACK_FROM)).coerceIn(0f, 1f)
        if (a <= 0f || t >= BLACK_TO) return
        gl.sprite(0f, 0f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f * a)
        gl.flush(0, Ps2Gl.Blend.ALPHA)
    }

    // ---- the orbs ----

    private val rnd = java.util.Random()

    /**
     * The orbs ride one ring as the BIOS turns it: orb k at Theta + k psi round it, Theta the common
     * spin and psi the spacing, which turns about 6 degrees a second, so the seven fall into three,
     * four or five groups or spread evenly as psi passes 120, 90, 72 or 360 m / 7. Where psi starts
     * is the look of this boot.
     */
    private val psi0 = rnd.nextFloat() * 360f
    private val theta0 = rnd.nextFloat() * 360f
    private val flipPhase = rnd.nextFloat() * TAU

    /** Where each orb comes in from: off to the side and further away. */
    private val gatherFrom = Array(7) { k ->
        val a = TAU * k / 7f + rnd.nextFloat() * 0.6f
        val r = 2.0f + rnd.nextFloat() * 0.7f
        floatArrayOf(r * cos(a), r * sin(a) * 0.8f, 1.6f + rnd.nextFloat() * 0.8f)
    }

    /** Their colours while they gather, before all turn the menu's blue. */
    private val gatherColour = arrayOf(
        floatArrayOf(11f, 120f, 30f), floatArrayOf(109f, 22f, 82f), floatArrayOf(120f, 72f, 20f), floatArrayOf(109f, 120f, 128f),
        floatArrayOf(101f, 32f, 42f), floatArrayOf(15f, 118f, 90f), floatArrayOf(70f, 40f, 128f),
    )

    private val orb = FloatArray(3)

    /**
     * Orb [k] at [t] in the console's camera space ([orb] = x, y, z): on a ring through the hub whose
     * normal turns about the scene's right-hand axis, its radius easing out to 16.85 after the orbs
     * gather ([ringScale] shrinks it to System Configuration's hub). While gathering each swirls in
     * from [gatherFrom].
     */
    private fun orbAt(k: Int, t: Float, ringScale: Float = 1f) {
        val f = t * FIELDS
        val r = (16.85f - 3.56f * exp(-(f - 552f) / 215f)) * ringScale
        val flip = flipPhase + FLIP_RATE * f
        val nx = cos(flip) * OE1[0] + sin(flip) * OE2[0]
        val ny = cos(flip) * OE1[1] + sin(flip) * OE2[1]
        val nz = cos(flip) * OE1[2] + sin(flip) * OE2[2]
        // In the ring: u along the flip axis, w = n x u.
        val wx = ny * OA[2] - nz * OA[1]; val wy = nz * OA[0] - nx * OA[2]; val wz = nx * OA[1] - ny * OA[0]
        val th = (theta0 + THETA_RATE * f + k * (psi0 + PSI_RATE * f)) * DEG
        val c = cos(th); val s = sin(th)
        var x = r * (c * OA[0] + s * wx)
        var y = r * (c * OA[1] + s * wy)
        var z = r * (c * OA[2] + s * wz)
        val g = smooth((t - GATHER_FROM) / (GATHER_TO - GATHER_FROM))
        val away = (1f - g) * sqrt(1f - g)
        if (away > 0f) {
            val o = gatherFrom[k]
            val swirl = 1.4f * (1f - g)
            val sc = cos(swirl); val ss = sin(swirl)
            x += (o[0] * sc - o[1] * ss) * away * 16.85f
            y += (o[0] * ss + o[1] * sc) * away * 16.85f
            z += o[2] * away * 16.85f
        }
        orb[0] = ORB_CX + x; orb[1] = ORB_CY + y; orb[2] = ORB_CZ + z
    }

    /**
     * The orbs as the menu draws them: each a line trail of its last 1.9 s, a soft glow (TEXOCRBL,
     * (48, 98, 128) at alpha 60) and a white heart (TEXOCRLE), all scaled for depth.
     */
    private fun orbs(t: Float, ringScale: Float = 1f, room: Int = 0) {
        val on = ((t - GATHER_FROM) / 0.4f).coerceIn(0f, 1f)
        val blue = smooth((t - 7.6f) / 1.65f)
        val trail = on * (0.25f + 0.75f * smooth((t - 8.6f) / 0.8f))
        for (k in 0 until 7) {
            val col = gatherColour[k]
            val r = col[0] + (48f - col[0]) * blue; val g = col[1] + (98f - col[1]) * blue; val b = col[2] + (128f - col[2]) * blue
            // The trail: 48 segments 3 frames apart (2.4 s), each channel fading at its own rate, red
            // as (1 - x)^4, green (1 - x)^2 and blue straight down, x = i / 43, as the BIOS colours it.
            var lx = 0f; var ly = 0f
            var lr = 0f; var lg = 0f; var lb = 0f
            for (i in 0..48) {
                val ti = t - i * 3f / FIELDS
                if (ti < GATHER_FROM) break
                orbAt(k, ti, ringScale)
                val x = 320f + 512f * orb[0] / orb[2]
                val y = 224f + 481.40f * orb[1] / orb[2]
                val fx = (1f - i / 43f).coerceAtLeast(0f)
                val cr = r * fx * fx * fx * fx * trail; val cg = g * fx * fx * trail; val cb = b * fx * trail
                if (i > 0) gl.line(lx, ly, x, y, lr, lg, lb, 128f, cr, cg, cb, 128f)
                lx = x; ly = y; lr = cr; lg = cg; lb = cb
            }
        }
        // The trails are drawn over what is there, as the BIOS draws them: crossing ones do not add up,
        // and in System Configuration their dark tails darken the room.
        gl.flush(0, Ps2Gl.Blend.OPAQUE)
        for (pass in 0..1) {
            for (k in 0 until 7) {
                orbAt(k, t, ringScale)
                if (orb[2] < 5f) continue
                val s = ORB_CZ / orb[2]
                val x = 320f + 512f * orb[0] / orb[2]
                val y = 224f + 481.40f * orb[1] / orb[2]
                if (pass == 0) {
                    val col = gatherColour[k]
                    val r = col[0] + (48f - col[0]) * blue; val g = col[1] + (98f - col[1]) * blue; val b = col[2] + (128f - col[2]) * blue
                    val half = 31.5f * s
                    gl.sprite(x - half, y - half, x + half, y + half, 0f, 0f, 1f, 1f, r, g, b, (if (room == 2) 128f else 60f) * on)
                } else {
                    val half = 4.6f * s
                    val c = if (room == 2) 255f else 128f
                    gl.sprite(x - half, y - half, x + half, y + half, 0f, 0f, 1f, 1f, c, c, c, 128f * on)
                }
            }
            gl.flush(if (pass == 0) softDisc else hardDisc, Ps2Gl.Blend.ADD)
        }
    }

    /** The menu softens everything but its text: five passes through a 320x150 copy and back. */
    private fun soften() {
        repeat(5) {
            small.bind()
            gl.blit(target, Ps2Gl.Blend.OPAQUE)
            target.bind()
            gl.blit(small, Ps2Gl.Blend.OPAQUE)
        }
    }

    // ---- System Configuration's room ----

    private val sysRoom = bios?.let { Ps2SysRoom(gl, it) }
    private var roomSeen = -1f
    private var roomEnteredAt = 0f

    /** How blue each cube place is, easing as the focus moves (the BIOS fades it in about 0.2 s). */
    private val slotBlue = FloatArray(ROOM_SLOTS)
    private var roomFirst = 0

    /**
     * System Configuration's room as the BIOS draws it behind its text ([Ps2SysRoom]), timed by the
     * frame counter from PS2 Mode's boot as the BIOS's is from its own, showing the device's clock.
     */
    fun room(t: Float, dt: Float, w: Int, h: Int) {
        lastTime = t
        val room = sysRoom
        if (roomSeen < 0f || t - roomSeen > 0.25f) roomEnteredAt = t
        roomSeen = t
        if (room != null) {
            val count = Ps2Room.count.coerceAtLeast(1)
            val focus = Ps2Room.focus.coerceIn(0, count - 1)
            val slots = min(ROOM_SLOTS, count)
            if (focus < roomFirst) roomFirst = focus
            if (focus >= roomFirst + slots) roomFirst = focus - slots + 1
            roomFirst = roomFirst.coerceIn(0, max(0, count - slots))
            for (i in 0 until slots) {
                val want = if (roomFirst + i == focus) 1f else 0f
                slotBlue[i] += (want - slotBlue[i]) * min(1f, dt / 0.08f)
            }
            val now = java.time.LocalTime.now()
            val clock = Ps2SysRoom.Clock(now.hour, now.minute, now.second + now.nano / 1e9f)
            room.draw(t * FIELDS, (t - roomEnteredAt) * FIELDS, clock, focus - roomFirst, slots, slotBlue) { intoCopy ->
                orbs(t, ringScale = HUB_RING, room = if (intoCopy) 2 else 1)
            }
            room.frame.bind()
            gl.sprite(0f, 0f, 640f, 52f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
            gl.sprite(0f, 392f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
            gl.flush(0, Ps2Gl.Blend.OPAQUE)
        }
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(0, 0, w, h)
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val (vx, vy, vw, vh) = Ps2View.letterbox(w, h)
        GLES30.glViewport(vx, vy, vw, vh)
        if (room != null) gl.blit(room.frame, Ps2Gl.Blend.OPAQUE)
    }

    // ---- the main menu ----

    private fun menu() {
        val f = font ?: return
        val hints = ArrayList<Triple<Ps2Button, Float, Float>>()
        fun hint(b: Ps2Button, label: String, x: Float) {
            f.draw(gl, label, x + 28f, 394f, 96f, 96f, 96f, 128f, 0.8f)
            hints += Triple(b, x, x + 28f + f.width(label, 0.8f))
        }
        if (confirming) {
            confirm(f)
            hint(Ps2Button.CROSS, "Enter", 213f)
            hint(Ps2Button.CIRCLE, "Back", 357f)
        } else {
            val items = arrayOf("Browser", "System Configuration")
            for ((i, s) in items.withIndex()) {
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

    /**
     * "Exit PS2 Mode?" in the BIOS's dialog style, where the menu's rows were: the question, then
     * Yes / No under it with the choice in cyan.
     */
    private fun confirm(f: Ps2Font) {
        val q = "Exit PS2 Mode?"
        f.draw(gl, q, 432f - f.width(q) / 2f, 196f, 100f, 100f, 100f, 128f)
        val yes = "Yes"; val no = "No"
        fun col(on: Boolean) = if (on) floatArrayOf(30f, 110f, 156f) else floatArrayOf(44f, 44f, 44f)
        val cy = col(confirmYes); val cn = col(!confirmYes)
        f.draw(gl, yes, 390f - f.width(yes) / 2f, 248f, cy[0], cy[1], cy[2], 128f)
        f.draw(gl, no, 474f - f.width(no) / 2f, 248f, cn[0], cn[1], cn[2], 128f)
    }

    private companion object {
        const val FOG_IN = 0.9f
        const val TITLE_IN = 1.68f
        const val TITLE_OUT = 3.22f
        const val TITLE_FADE = 0.47f
        const val BLACK_FROM = 6.45f
        const val BLACK_TO = 7.0f
        const val GATHER_FROM = 7.35f
        const val GATHER_TO = 9.1f
        const val MENU_AT = 9.25f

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

        /** Cubes: half an edge in the camera's units, the camera's focal length in pixels, the light. */
        const val CUBE_HALF = 0.30f
        const val FOCAL = 520f
        const val LIGHT_X = -0.45f
        const val LIGHT_Y = -0.6f
        const val LIGHT_Z = -0.66f

        /** A quad's corners as two triangles. */
        val STRIP = intArrayOf(0, 1, 2, 1, 2, 3)

        /** Each face's corners in strip order, wound outward. */
        val FACES = arrayOf(
            intArrayOf(0, 4, 2, 6), intArrayOf(1, 3, 5, 7), // -x, +x
            intArrayOf(0, 1, 4, 5), intArrayOf(2, 6, 3, 7), // -y, +y
            intArrayOf(0, 2, 1, 3), intArrayOf(4, 5, 6, 7), // -z, +z
        )

        /** System Configuration's five cube places. */
        const val ROOM_SLOTS = 5

        /** The console's fields a second: the BIOS's frame counter's rate. */
        const val FIELDS = 59.94f

        /**
         * The orbs' ring in the console's camera space: its centre (the clock's hub), the axis its normal
         * turns about (the scene's right) with two axes square to it, and its rates a frame: the flip
         * (radians), the common spin and the spacing (degrees).
         */
        const val ORB_CX = -10.4411f
        const val ORB_CY = -0.2276f
        const val ORB_CZ = 102.9865f
        val OA = floatArrayOf(0.98912f, -0.02416f, 0.14513f)
        val OE1 = floatArrayOf(0.0239f, 0.99971f, 0.00351f)
        val OE2 = floatArrayOf(-0.14517f, 0f, 0.98941f)
        const val FLIP_RATE = -0.0315f
        const val THETA_RATE = -2.22f
        const val PSI_RATE = -0.103f
        /** System Configuration's orbs circle the hub smaller: 45 frame pixels across its ring's radius. */
        const val HUB_RING = 0.537f

        fun smooth(x: Float): Float { val c = x.coerceIn(0f, 1f); return c * c * (3f - 2f * c) }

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
