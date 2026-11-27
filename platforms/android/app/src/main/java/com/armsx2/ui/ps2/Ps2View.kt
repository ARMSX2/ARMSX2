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
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * PS2 Mode's screen: the console's boot, then its main menu, drawn on its own GL thread from the
 * user's BIOS. The scenes follow the BIOS's own draws (captured from the real BIOS running in
 * ARMSX2): the boot flies through six fog planes (TEXOFOG4/2/1, added at GS FIX 20) over the
 * previous frame kept at FIX 80, with drifting particles and glass cubes, and ARMSX2 where the BIOS
 * shows its maker; the menu is the ring of orbs with their trails and bloom, and the BIOS font.
 */
@SuppressLint("ViewConstructor")
class Ps2View(context: Context, private val biosFile: File?, private val onExit: () -> Unit) :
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

    /** Touch in frame coordinates (640x448) goes to the menu as a tap. */
    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (e.actionMasked == MotionEvent.ACTION_UP) {
            val (fx, fy) = toFrame(e.x, e.y)
            thread?.tap(fx, fy)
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
                scene = Ps2Scene(gl, bios, onExit = { post { onExit() } })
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
 * The boot and the main menu. Times are seconds since PS2 Mode started, on the console's schedule
 * (measured from the real BIOS: fog from 1.3 s, the maker's name 2.0-3.7 s, a rush forward from
 * 5.5 s, black 6.6-7.5 s, the orbs gathering 7.8-9.3 s, the menu from 9.4 s).
 */
internal class Ps2Scene(private val gl: Ps2Gl, bios: Ps2Bios?, private val onExit: () -> Unit) {
    private val ok = bios != null
    private val fog = IntArray(3)
    private var disc = 0
    private var glow = 0
    private var rim = 0
    private var reflection = 0
    private var buttons = 0
    private var fontTex = 0
    private var font: Ps2Font? = null
    private val feedback = arrayOf(Ps2Gl.Target(640, 448), Ps2Gl.Target(640, 448))
    private val bloomA = Ps2Gl.Target(160, 112)
    private val bloomB = Ps2Gl.Target(160, 112)
    private var cur = 0

    @Volatile private var music: ShortArray? = null
    private var musicTrack: AudioTrack? = null
    private var musicStarted = false

    private var selection = 0
    private var menuSince = -1f
    private var confirming = false
    private var confirmYes = false
    private var exitAt = -1f
    private var lastTime = 0f

    init {
        if (bios != null) {
            fun tex(name: String, repeat: Boolean = false) = bios.texture(name)?.let { gl.texture(it, repeat = repeat) } ?: 0
            fog[0] = tex("TEXOFOG4", true); fog[1] = tex("TEXOFOG2", true); fog[2] = tex("TEXOFOG1", true)
            disc = tex("TEXBNAV1"); glow = tex("TEXBNAV2"); rim = tex("TEXOCRLE"); reflection = tex("TEXOREF")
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
            Ps2Button.CIRCLE -> { confirming = true; confirmYes = false }
            else -> {}
        }
    }

    fun tap(x: Float, y: Float) {
        if (lastTime < MENU_AT) return
        if (confirming) {
            if (y in 250f..300f) {
                val yes = x < 432f
                if (yes == confirmYes) { confirming = false; if (yes) exitAt = lastTime } else confirmYes = yes
            } else if (y > 360f) confirming = false
            return
        }
        when {
            y in 185f..217f -> selection = 0
            y in 217f..253f -> selection = 1
            y > 380f && x > 480f -> { confirming = true; confirmYes = false }
        }
    }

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

        // The new frame starts as the last one at FIX 80 (5/8), the trails of everything that moves.
        val prev = feedback[cur]
        cur = 1 - cur
        val target = feedback[cur]
        target.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        if (ok) {
            gl.blit(prev, Ps2Gl.Blend.FADE_FIXED, fix = if (t < MENU_AT) 80 else 64)
            if (t < BLACK_FROM) boot(t, prev)
            if (t >= GATHER_FROM) orbs(t)
        }

        // Present: the frame letterboxed 4:3, then what isn't trailed (text, fades) on top.
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(0, 0, w, h)
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val (vx, vy, vw, vh) = Ps2View.letterbox(w, h)
        GLES30.glViewport(vx, vy, vw, vh)
        gl.blit(target, Ps2Gl.Blend.OPAQUE)
        if (!ok) return
        if (t >= GATHER_FROM) bloom(target, vx, vy, vw, vh)
        title(t)
        fades(t)
        if (t >= MENU_AT) menu(t)
        if (exitAt >= 0) {
            val k = ((t - exitAt) / 0.6f).coerceIn(0f, 1f)
            gl.sprite(0f, 0f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f * k)
            gl.flush(0, Ps2Gl.Blend.ALPHA)
        }
    }

    // ---- boot ----

    /** Fog cell size of the nearest plane in frame pixels: measured 54 at 2.5 s, 64 at 4.0, 76 at 5.5, 116 at 6.26. */
    private fun zoom(t: Float): Float {
        val rush = max(0f, t - 5.5f)
        return 53.7f * exp(0.117f * (t - 2.5f) + 0.55f * rush * rush)
    }

    private fun boot(t: Float, prev: Ps2Gl.Target) {
        val fadeIn = ((t - FOG_IN) / 0.25f).coerceIn(0f, 1f)
        if (fadeIn <= 0f) return
        // The nebula's centre drifts up and to the right as the camera moves (283,175 -> 337,135).
        val k = ((t - 2.5f) / 3.76f).coerceIn(-0.4f, 1f)
        val cx = 283f + 54f * k
        val cy = 175f - 40f * k
        val angle = (-1.6f + 3.2f * (t - 2.5f)) * (PI.toFloat() / 180f)
        val ca = cos(angle); val sa = sin(angle)
        for (layer in 5 downTo 0) {
            val cell = zoom(t) * Math.pow(1.05, layer.toDouble()).toFloat()
            val pcx = cx - layer * 2.2f
            val pcy = cy - layer * 2.8f
            val n = (760f / cell).toInt() + 2
            val scroll = (layer * 0.37f + t * 0.011f * (layer % 3 + 1)) % 1f
            for (gy in -n..n) for (gx in -n..n) {
                val corners = arrayOf(floatArrayOf(gx - 0.5f, gy - 0.5f), floatArrayOf(gx + 0.5f, gy - 0.5f),
                    floatArrayOf(gx - 0.5f, gy + 0.5f), floatArrayOf(gx + 0.5f, gy + 0.5f))
                val pts = corners.map { (u, v) ->
                    val x = u * cell; val y = v * cell * 0.92f
                    floatArrayOf(pcx + x * ca - y * sa, pcy + x * sa + y * ca)
                }
                if (pts.all { it[0] < -40f } || pts.all { it[0] > 680f } || pts.all { it[1] < -40f } || pts.all { it[1] > 488f }) continue
                val col = pts.map { p -> falloff(p[0] - cx, p[1] - cy) * fadeIn }
                if (col.all { it <= 0f }) continue
                val uv = corners.map { (u, v) -> floatArrayOf((u + 0.5f) * 0.5f + scroll, (v + 0.5f) * 0.5f) }
                fun vtx(i: Int) = gl.v(pts[i][0], pts[i][1], uv[i][0], uv[i][1], 19f * col[i], 30f * col[i], 76f * col[i], 128f)
                vtx(0); vtx(1); vtx(2); vtx(1); vtx(2); vtx(3)
            }
            gl.flush(fog[layer % 3], Ps2Gl.Blend.ADD_FIXED, fix = 20)
        }
        cubes(t, fadeIn, prev)
        particles(t, fadeIn)
    }

    /** The fog planes' vertex colours: full at the nebula's centre, falling off well inside the frame. */
    private fun falloff(dx: Float, dy: Float): Float {
        val d = sqrt(dx * dx + dy * dy * 1.7f) / 255f
        val v = (1f - d).coerceIn(0f, 1f)
        return v * v
    }

    /** A drifting light: a small coloured core trailing a fading line of its own colour. */
    private class Mote(val x: Float, val y: Float, val vx: Float, val vy: Float, val r: Float, val g: Float, val b: Float,
                       val phase: Float, val wobble: Float)

    private val motes = run {
        val rnd = java.util.Random(11)
        val palette = arrayOf(floatArrayOf(128f, 24f, 40f), floatArrayOf(24f, 128f, 48f), floatArrayOf(80f, 48f, 128f),
            floatArrayOf(110f, 30f, 90f), floatArrayOf(40f, 64f, 128f))
        List(6) {
            val c = palette[it % palette.size]
            Mote(170f + rnd.nextFloat() * 300f, 120f + rnd.nextFloat() * 200f, (rnd.nextFloat() - 0.5f) * 40f, (rnd.nextFloat() - 0.5f) * 24f,
                c[0], c[1], c[2], rnd.nextFloat() * 6f, 10f + rnd.nextFloat() * 18f)
        }
    }

    private fun motePos(m: Mote, t: Float): FloatArray {
        val s = max(0f, t - FOG_IN)
        // They wander on slow curves; from 5 s they streak off with the camera's rush.
        val streak = max(0f, t - 5f)
        val x = m.x + m.vx * s + m.wobble * sin(s * 1.1f + m.phase) + (m.x - 320f) * 0.8f * streak * streak
        val y = m.y + m.vy * s + m.wobble * 0.6f * cos(s * 0.8f + m.phase) + (m.y - 224f) * 0.8f * streak * streak
        return floatArrayOf(x, y)
    }

    private fun particles(t: Float, alpha: Float) {
        // Trails: the last ~0.7 s of each path, as the BIOS's line strips, fading to nothing.
        for (m in motes) {
            var last: FloatArray? = null
            for (i in 0..22) {
                val p = motePos(m, t - i * 0.03f)
                val a = (1f - i / 22f) * alpha
                last?.let { q ->
                    gl.v(q[0], q[1], 0f, 0f, m.r, m.g, m.b, 110f * a)
                    gl.v(p[0], p[1], 0f, 0f, m.r, m.g, m.b, 110f * a)
                }
                last = p
            }
        }
        gl.flush(0, Ps2Gl.Blend.ADD, mode = GLES30.GL_LINES)
        for (m in motes) {
            val (x, y) = motePos(m, t)
            gl.sprite(x - 6f, y - 6f, x + 6f, y + 6f, 0f, 0f, 1f, 1f, m.r, m.g, m.b, 40f * alpha)
        }
        gl.flush(glow, Ps2Gl.Blend.ADD)
        for (m in motes) {
            val (x, y) = motePos(m, t)
            gl.sprite(x - 2f, y - 2f, x + 2f, y + 2f, 0f, 0f, 1f, 1f, (m.r + 128f) / 2f, (m.g + 128f) / 2f, (m.b + 128f) / 2f, 128f * alpha)
        }
        gl.flush(disc, Ps2Gl.Blend.ADD)
    }

    private class Cube(val x: Float, val y: Float, val size: Float, val ax: Float, val ay: Float, val spin: Float, val dx: Float, val dy: Float)

    private val cubeList = listOf(
        Cube(461f, 240f, 50f, 0.6f, 0.3f, 0.35f, 6f, 2f), Cube(275f, 174f, 56f, 0.2f, 0.8f, -0.28f, -5f, 3f),
        Cube(486f, 91f, 64f, 0.9f, 0.4f, 0.22f, 4f, -2f), Cube(110f, 109f, 64f, 0.4f, 0.9f, -0.31f, -4f, 2f),
        Cube(144f, 347f, 62f, 0.7f, 0.2f, 0.26f, 5f, -3f),
    )

    /**
     * Glass cubes, as the BIOS draws them: each face shows what is behind it a little darker (the
     * frame itself, sampled under the face), a faint TEXOREF reflection over that at FIX 42, and the
     * face edges catching a little light.
     */
    private fun cubes(t: Float, alpha: Float, behind: Ps2Gl.Target) {
        val s = max(0f, t - FOG_IN)
        for (c in cubeList) {
            val a = s * c.spin
            val cx = c.x + c.dx * s
            val cy = c.y + c.dy * s
            val faces = cubeFaces(a + c.ax, a * 0.7f + c.ay, c.size)
            for ((i, f) in faces.withIndex()) {
                val shade = (108f + 6f * i) * alpha
                fun vtx(j: Int) {
                    val x = cx + f[j][0]; val y = cy + f[j][1]
                    gl.v(x, y, x / 640f, 1f - y / 448f, shade * 0.9f, shade * 0.9f, shade, 128f)
                }
                vtx(0); vtx(1); vtx(2); vtx(1); vtx(2); vtx(3)
            }
            gl.flush(behind.tex, Ps2Gl.Blend.ALPHA)
            for (f in faces) quad(f, cx, cy, 12f * alpha, 12f * alpha, 14f * alpha, 128f)
            gl.flush(reflection, Ps2Gl.Blend.ADD_FIXED, fix = 42)
            for (f in faces) {
                val order = intArrayOf(0, 1, 1, 3, 3, 2, 2, 0)
                for (j in order) gl.v(cx + f[j][0], cy + f[j][1], 0f, 0f, 90f, 90f, 110f, 26f * alpha)
            }
            gl.flush(0, Ps2Gl.Blend.ADD, mode = GLES30.GL_LINES)
        }
    }

    private fun quad(f: Array<FloatArray>, cx: Float, cy: Float, r: Float, g: Float, b: Float, a: Float) {
        val uv = arrayOf(floatArrayOf(0f, 0f), floatArrayOf(1f, 0f), floatArrayOf(0f, 1f), floatArrayOf(1f, 1f))
        fun vtx(i: Int) = gl.v(cx + f[i][0], cy + f[i][1], uv[i][0], uv[i][1], r, g, b, a)
        vtx(0); vtx(1); vtx(2); vtx(1); vtx(2); vtx(3)
    }

    /** The faces of a cube turned by (yaw, pitch), as projected screen quads, those facing the viewer. */
    private fun cubeFaces(yaw: Float, pitch: Float, size: Float): List<Array<FloatArray>> {
        val cyw = cos(yaw); val syw = sin(yaw); val cp = cos(pitch); val sp = sin(pitch)
        fun rot(x: Float, y: Float, z: Float): FloatArray {
            val x1 = x * cyw + z * syw; val z1 = -x * syw + z * cyw
            val y2 = y * cp - z1 * sp; val z2 = y * sp + z1 * cp
            val persp = 3.2f / (3.2f + z2)
            return floatArrayOf(x1 * size * 0.5f * persp, y2 * size * 0.5f * persp * 0.92f, z2)
        }
        val faces = arrayOf(
            arrayOf(floatArrayOf(-1f, -1f, -1f), floatArrayOf(1f, -1f, -1f), floatArrayOf(-1f, 1f, -1f), floatArrayOf(1f, 1f, -1f)),
            arrayOf(floatArrayOf(1f, -1f, 1f), floatArrayOf(-1f, -1f, 1f), floatArrayOf(1f, 1f, 1f), floatArrayOf(-1f, 1f, 1f)),
            arrayOf(floatArrayOf(-1f, -1f, 1f), floatArrayOf(-1f, -1f, -1f), floatArrayOf(-1f, 1f, 1f), floatArrayOf(-1f, 1f, -1f)),
            arrayOf(floatArrayOf(1f, -1f, -1f), floatArrayOf(1f, -1f, 1f), floatArrayOf(1f, 1f, -1f), floatArrayOf(1f, 1f, 1f)),
            arrayOf(floatArrayOf(-1f, -1f, 1f), floatArrayOf(1f, -1f, 1f), floatArrayOf(-1f, -1f, -1f), floatArrayOf(1f, -1f, -1f)),
            arrayOf(floatArrayOf(-1f, 1f, -1f), floatArrayOf(1f, 1f, -1f), floatArrayOf(-1f, 1f, 1f), floatArrayOf(1f, 1f, 1f)),
        )
        return faces.map { f -> Array(4) { rot(f[it][0], f[it][1], f[it][2]) } }.filter { q ->
            val ax = q[1][0] - q[0][0]; val ay = q[1][1] - q[0][1]
            val bx = q[2][0] - q[0][0]; val by = q[2][1] - q[0][1]
            ax * by - ay * bx < 0f
        }
    }

    /** ARMSX2 where the BIOS shows its maker: centred on the same line, fading in and out on its schedule. */
    private fun title(t: Float) {
        val f = font ?: return
        val a = when {
            t < TITLE_FROM -> 0f
            t < TITLE_FROM + 0.35f -> (t - TITLE_FROM) / 0.35f
            t < TITLE_TO - 0.5f -> 1f
            t < TITLE_TO -> (TITLE_TO - t) / 0.5f
            else -> 0f
        }
        if (a <= 0f) return
        val text = "ARMSX2"
        val spacing = 6f
        val w = f.width(text) + spacing * (text.length - 1)
        f.draw(gl, text, 351f - w / 2f, 204f, 120f, 120f, 124f, 120f * a, 1f, spacing)
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
    }

    private fun fades(t: Float) {
        // To black after the rush, black until the lights gather.
        val a = when {
            t < BLACK_FROM -> 0f
            t < BLACK_FROM + 0.4f -> (t - BLACK_FROM) / 0.4f
            t < GATHER_FROM -> 1f
            else -> 0f
        }
        if (a <= 0f) return
        gl.sprite(0f, 0f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f * a)
        gl.flush(0, Ps2Gl.Blend.ALPHA)
    }

    // ---- the orbs ----

    /** Ring centre and radius in frame pixels, from the main menu's own glow sprites. */
    private val ringX = 262f
    private val ringY = 214f
    private val ringR = 64f

    /** Each orb keeps its own tilted orbit (their trails cross), all turning at the same pace. */
    private class Orbit(val tiltX: Float, val tiltZ: Float, val phase: Float)

    private val orbits = List(8) {
        Orbit(tiltX = 0.95f + 0.28f * sin(it * 2.1f), tiltZ = -0.35f + 0.3f * cos(it * 1.3f), phase = it * (2f * PI.toFloat() / 8f))
    }

    private fun orbPos(o: Orbit, t: Float): FloatArray {
        val a = o.phase + 0.9f * t
        val x = cos(a); val y0 = sin(a)
        val y = y0 * cos(o.tiltX); val z = y0 * sin(o.tiltX)
        val xr = x * cos(o.tiltZ) - y * sin(o.tiltZ); val yr = x * sin(o.tiltZ) + y * cos(o.tiltZ)
        return floatArrayOf(ringX + xr * ringR, ringY + yr * ringR, z)
    }

    /**
     * The orbs. They first show as dim coloured lights round the middle of the frame and close in
     * on their orbits, turning blue-white; then each is a soft blue glow, a white core and a trail.
     */
    private fun orbs(t: Float) {
        val g = ((t - GATHER_FROM) / (MENU_AT - 0.2f - GATHER_FROM)).coerceIn(0f, 1f)
        val ease = g * g * (3f - 2f * g)
        val rnd = java.util.Random(5)
        val tints = arrayOf(floatArrayOf(100f, 40f, 110f), floatArrayOf(40f, 110f, 60f), floatArrayOf(110f, 40f, 70f), floatArrayOf(60f, 60f, 128f))
        val pos = orbits.mapIndexed { i, o ->
            val p = orbPos(o, t)
            val sx = 170f + rnd.nextFloat() * 200f; val sy = 150f + rnd.nextFloat() * 140f
            val c = tints[i % tints.size]
            val r = c[0] + (48f - c[0]) * ease; val gg = c[1] + (98f - c[1]) * ease; val b = c[2] + (128f - c[2]) * ease
            floatArrayOf(sx + (p[0] - sx) * ease, sy + (p[1] - sy) * ease, r, gg, b)
        }
        val bright = 0.35f + 0.65f * ease
        if (ease > 0.7f) {
            for (o in orbits) {
                var last: FloatArray? = null
                for (i in 0..32) {
                    val p = orbPos(o, t - i * 0.03f)
                    val fadeT = (1f - i / 32f) * (ease - 0.7f) / 0.3f
                    last?.let { q ->
                        gl.v(q[0], q[1], 0f, 0f, 48f, 98f, 128f, 40f * fadeT)
                        gl.v(p[0], p[1], 0f, 0f, 48f, 98f, 128f, 40f * fadeT)
                    }
                    last = p
                }
            }
            gl.flush(0, Ps2Gl.Blend.ADD, mode = GLES30.GL_LINES)
        }
        for (p in pos) gl.sprite(p[0] - 26f, p[1] - 26f, p[0] + 26f, p[1] + 26f, 0f, 0f, 1f, 1f, p[2], p[3], p[4], 46f * bright)
        gl.flush(glow, Ps2Gl.Blend.ADD)
        for (p in pos) {
            val r = 3f + 2f * ease
            gl.sprite(p[0] - r, p[1] - r, p[0] + r, p[1] + r, 0f, 0f, 1f, 1f, 64f + 64f * ease, 64f + 64f * ease, 80f + 48f * ease, 128f * bright)
        }
        gl.flush(disc, Ps2Gl.Blend.ADD)
    }

    /** The menu's bloom: the frame shrunk to a quarter, softened, and added back faintly. */
    private fun bloom(frame: Ps2Gl.Target, vx: Int, vy: Int, vw: Int, vh: Int) {
        bloomA.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f); GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        gl.blit(frame, Ps2Gl.Blend.OPAQUE)
        bloomB.bind()
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        for ((dx, dy) in listOf(-6f to 0f, 6f to 0f, 0f to -6f, 0f to 6f, -4f to -4f, 4f to 4f, -4f to 4f, 4f to -4f)) {
            gl.sprite(dx, dy, 640f + dx, 448f + dy, 0f, 1f, 1f, 0f, 128f, 128f, 128f, 16f)
            gl.flush(bloomA.tex, Ps2Gl.Blend.ADD)
        }
        GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        GLES30.glViewport(vx, vy, vw, vh)
        gl.blit(bloomB, Ps2Gl.Blend.ADD, a = 18f)
    }

    // ---- the main menu ----

    private fun menu(t: Float) {
        val f = font ?: return
        val a = ((t - MENU_AT) / 0.4f).coerceIn(0f, 1f)
        val items = arrayOf("Browser", "System Configuration")
        for ((i, s) in items.withIndex()) {
            val w = f.width(s)
            val y = 189f + 32f * i
            if (i == selection) f.draw(gl, s, 432f - w / 2f, y, 30f, 110f, 156f, 128f * a)
            else f.draw(gl, s, 432f - w / 2f, y, 44f, 44f, 44f, 128f * a)
        }
        hint(f, Ps2Button.CROSS, "Enter", 217f, a)
        hint(f, Ps2Button.TRIANGLE, "Version", 507f, a)
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
        glyphs(a)
        if (confirming) confirm(f)
    }

    private val hintGlyphs = ArrayList<Triple<Ps2Button, Float, Float>>()

    private fun hint(f: Ps2Font, b: Ps2Button, label: String, x: Float, a: Float) {
        f.draw(gl, label, x + 24f, 390f, 100f, 100f, 100f, 128f * a, 0.8f)
        hintGlyphs += Triple(b, x, a)
    }

    /** The button glyphs, from the BIOS's own sheet (TEXCMARU: Square, Triangle / Cross, Circle). */
    private fun glyphs(alpha: Float) {
        for ((b, x, a) in hintGlyphs) {
            val (u, v) = when (b) {
                Ps2Button.SQUARE -> 0f to 0f
                Ps2Button.TRIANGLE -> 0.5f to 0f
                Ps2Button.CROSS -> 0f to 0.5f
                else -> 0.5f to 0.5f
            }
            gl.sprite(x, 398f, x + 19f, 417f, u, v, u + 0.5f, v + 0.5f, 128f, 128f, 128f, 128f * a * alpha)
        }
        hintGlyphs.clear()
        gl.flush(buttons, Ps2Gl.Blend.ALPHA)
    }

    /** "Exit PS2 Mode?" in the BIOS's dialog style: white text, Yes / No with the choice in cyan. */
    private fun confirm(f: Ps2Font) {
        gl.sprite(0f, 0f, 640f, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 80f)
        gl.flush(0, Ps2Gl.Blend.ALPHA)
        val q = "Exit PS2 Mode?"
        f.draw(gl, q, 432f - f.width(q) / 2f, 210f, 100f, 100f, 100f, 128f)
        val yes = "Yes"; val no = "No"
        f.draw(gl, yes, 390f - f.width(yes) / 2f, 254f, if (confirmYes) 30f else 44f, if (confirmYes) 110f else 44f, if (confirmYes) 156f else 44f, 128f)
        f.draw(gl, no, 474f - f.width(no) / 2f, 254f, if (!confirmYes) 30f else 44f, if (!confirmYes) 110f else 44f, if (!confirmYes) 156f else 44f, 128f)
        gl.flush(fontTex, Ps2Gl.Blend.ALPHA)
    }

    private companion object {
        const val FOG_IN = 1.3f
        const val TITLE_FROM = 2.0f
        const val TITLE_TO = 3.7f
        const val BLACK_FROM = 6.6f
        const val GATHER_FROM = 7.8f
        const val MENU_AT = 9.4f
    }
}
