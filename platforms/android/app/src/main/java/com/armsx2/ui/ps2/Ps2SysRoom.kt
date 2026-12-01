package com.armsx2.ui.ps2

import android.opengl.GLES30
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * The OSD's stage, drawn the way the BIOS draws it, pass for pass, at the console's own 640 x 224
 * field resolution: a tunnel of TEXCKABE whose radius swells in a travelling wave; in System
 * Configuration a clock of twelve glass rods round a hub, the hour's rod set apart and cut where the
 * minutes fall, the wheel turning about that hour rod; the menu's orbs at the hub; the rods' glow; the
 * main menu's black veil with its soft round window; five softening passes; then the five glass cubes,
 * sharp, one per item shown. The main menu is the same stage, its tunnel 40 levels darker, no rods,
 * and the veil over all but the ring; System Configuration lifts the tunnel and draws the veil away.
 *
 * Everything sits in the console's camera space: frame x = 320 + 512 X / Z, frame y = 224 + 481.4 Y / Z.
 * Time is the BIOS's frame counter (59.94 a second); its cubes turn by that counter from boot.
 */
internal class Ps2SysRoom(private val gl: Ps2Gl, private val bios: Ps2Bios) {
    private var depth = 0
    /**
     * The GS's frame, its untinted copy (0x1A40) and its scratch buffer (0x2300), a field each
     * across the whole frame, at the scene's scale ([resize]).
     */
    lateinit var frame: Ps2Gl.Target
        private set
    private lateinit var copy: Ps2Gl.Target
    private lateinit var scratch: Ps2Gl.Target
    /**
     * The softening passes' buffers, at the console's own size whatever the scene's scale: the frame
     * as one field ([mid], the frame's width by 224 rows) and the smaller buffer (half that width by
     * 150 rows, as the BIOS's 320 x 150), so the passes blur as far as the BIOS's do.
     */
    private lateinit var mid: Ps2Gl.Target
    private lateinit var small: Ps2Gl.Target
    private var built = false

    /** (Re)makes the targets for a field of [w] x [h] pixels, at the frame and scale [gl] has now. */
    fun resize(w: Int, h: Int) {
        if (built) {
            frame.release(); copy.release(); scratch.release(); mid.release(); small.release()
            gl.releaseDepth(depth)
        }
        depth = gl.depthBuffer(w, h)
        frame = Ps2Gl.Target(w, h, depth)
        copy = Ps2Gl.Target(w, h, depth)
        scratch = Ps2Gl.Target(w, h, depth)
        val fieldW = maxOf(2, Math.round(gl.frameW))
        mid = Ps2Gl.Target(fieldW, Math.round(gl.fieldH))
        small = Ps2Gl.Target(maxOf(1, fieldW / 2), Math.round(smallRows()))
        built = true
    }

    fun release() {
        if (!built) return
        frame.release(); copy.release(); scratch.release(); mid.release(); small.release()
        gl.releaseDepth(depth)
        built = false
    }

    private fun tex(name: String, repeat: Boolean = true) = bios.texture(name)?.let { gl.texture(it, repeat = repeat) } ?: 0
    private val kabe = tex("TEXCKABE")
    private val bump = tex("TEXCBUMP")
    private val binv = tex("TEXCBINV")
    private val flow = tex("TEXCFLOW")
    private val refa = tex("TEXCREFA")

    /** The clock the rods show: hour 0..23, minute, second with its fraction. */
    class Clock(val hour: Int, val minute: Int, val second: Float)

    /**
     * What the stage shows this frame. [tunnel]: the tunnel is drawn, [lift] added to its colours
     * (-40 in the main menu, 0 in System Configuration). [rods]: the clock's rods and their glow.
     * [veil]: the main menu's black veil at that alpha outside its window (0 = none); [black]: the
     * whole frame darkened at that alpha instead (the menu's fade from black). [cubes]: how many cube
     * places are drawn, [focus] the focused one, [blue] each place's focus colour; [cubeScale] and
     * [cubeShift] each place's size (1 = full) and sideways offset in camera units as they come and go.
     */
    class Stage {
        var tunnel = true
        var lift = 0f
        var rods = true
        var veil = 0f
        var black = 0f
        var cubes = 0
        var focus = -1
        val blue = FloatArray(5)
        val cubeScale = FloatArray(5) { 1f }
        val cubeShift = FloatArray(10)
    }

    /**
     * Draws the stage into [frame] for BIOS frame [f], showing [clock], as [st] says. [orbs] draws the
     * menu's orbs into the current target: into the frame with the glow's own alpha, into the copy
     * with the copy's.
     */
    fun draw(f: Float, clock: Clock, st: Stage, orbs: (frame: Ps2Gl.Target, copy: Ps2Gl.Target) -> Unit) {
        frame.bind()
        GLES30.glClearColor(0f, 0f, 0f, 0f)
        GLES30.glClearDepthf(0f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT or GLES30.GL_DEPTH_BUFFER_BIT)
        if (st.tunnel) tunnel(f, st.lift)
        // The untinted tunnel kept for the glass to look through; the frame itself tinted violet.
        copy.bind(); copyFrom(frame, ct24 = true)
        scratch.bind(); copyFrom(frame, ct24 = true)
        frame.bind(); copyFrom(copy, r = 55f, g = 40f, b = 60f)
        if (st.rods) {
            rods(f, clock, orbs)
            glow(f)
        } else {
            drawOrbs(orbs)
        }
        frame.bind()
        if (st.black > 0f) {
            gl.gfull(0f, 0f, 0f, st.black)
            gl.gflush(0, Ps2Gl.Gs.DIM)
        } else if (st.veil > 0f) {
            veil(st.veil)
        }
        soften()
        if (st.cubes > 0) cubes(f, st)
    }

    /**
     * The main menu's veil: black over the whole frame but for a round window about the orbs'
     * ring, clear inside 74 pixels of (266, 224) and reaching [alpha] at 111 (both 16-sided).
     */
    /** The veil's corner points, kept from frame to frame. */
    private val veilPts = Array(6) { FloatArray(2) }

    private fun veil(alpha: Float) {
        fun ring(r: Float, k: Int, out: FloatArray) {
            val a = (k % 16) * 22.5f * DEG
            out[0] = VEIL_X + r * cos(a); out[1] = VEIL_Y + r * sin(a)
        }
        val i0 = veilPts[0]; val i1 = veilPts[1]; val o0 = veilPts[2]; val o1 = veilPts[3]
        val f0 = veilPts[4]; val f1 = veilPts[5]
        for (k in 0 until 16) {
            ring(VEIL_IN, k, i0); ring(VEIL_IN, k + 1, i1); ring(VEIL_OUT, k, o0); ring(VEIL_OUT, k + 1, o1)
            gl.g(i0[0], i0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, 0f); gl.g(i1[0], i1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, 0f); gl.g(o0[0], o0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha)
            gl.g(i1[0], i1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, 0f); gl.g(o0[0], o0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha); gl.g(o1[0], o1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha)
            // Out to well past the frame's edges, all at the veil's full alpha.
            ring(VEIL_FAR, k, f0); ring(VEIL_FAR, k + 1, f1)
            gl.g(o0[0], o0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha); gl.g(o1[0], o1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha); gl.g(f0[0], f0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha)
            gl.g(o1[0], o1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha); gl.g(f0[0], f0[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha); gl.g(f1[0], f1[1], 0f, 1f, 0f, 0f, 0f, 0f, 0f, alpha)
        }
        gl.gflush(0, Ps2Gl.Gs.DIM)
    }

    // ---- the tunnel ----

    private fun tunnel(f: Float, lift: Float) {
        val wave = f - 900f
        val v0 = 188.2f + 0.07683f * (f - 1000f)
        fun ringR(k: Int) = 6000f + 300f * cos((TAU * (k + 0.019532f * wave) / 12.8f + 2.5906f).toDouble()).toFloat()
        fun put(k: Int, j: Int) {
            val a = (j * 22.5f) * DEG
            val far = k > LAST_RING
            val kk = if (far) LAST_RING + 2 else k
            val rr = if (far) 0f else ringR(k)
            val dx = cos(a) * E1X + sin(a) * E2X
            val dy = cos(a) * E1Y + sin(a) * E2Y
            val dz = cos(a) * E1Z + sin(a) * E2Z
            val x = T0X + kk * TSX + rr * dx
            val y = T0Y + kk * TSY + rr * dy
            val z = T0Z + kk * TSZ + rr * dz
            val base = if (far) 40f else RING_BASE[k - FIRST_RING]
            val tint = if (far) 0f else RING_TINT[k - FIRST_RING]
            val lum = if (far) 40f else floor(base + 10f * cos(a))
            val r = max(0f, lum + lift)
            val g = max(0f, lum + tint + lift)
            gl.g(320f + 512f * x / z, 224f + 481.40f * y / z, 0f, z, (24f * j) / 64f, (v0 + 12f * k) / 64f, r, g, g, 64f)
        }
        for (k in FIRST_RING until LAST_RING + 1) for (j in 0 until 16) {
            put(k, j); put(k, j + 1); put(k + 1, j)
            put(k, j + 1); put(k + 1, j); put(k + 1, j + 1)
        }
        gl.gflush(kabe, Ps2Gl.Gs.OFF, whole = true)
    }

    /**
     * A full-frame copy of [src] into the bound target, modulated by (r, g, b) in the GS's whole steps;
     * [ct24] reads it as the GS's 24-bit frame. The menu's tunnel through the veil's window is a few
     * steps bright, and the GS's cut of its violet tint (55, 40, 60) leaves it half that and violet,
     * where a rounded tint left a grey-white crescent under the orbs.
     */
    private fun copyFrom(src: Ps2Gl.Target, r: Float = 128f, g: Float = 128f, b: Float = 128f, ct24: Boolean = false) {
        gl.gfull(r, g, b, 128f)
        gl.gflush(src.tex, Ps2Gl.Gs.OFF, ct24 = ct24, whole = true)
    }

    // ---- the clock's rods ----

    /** One rod's faces in camera space, with their outward normals, for the passes that follow. */
    private class Face {
        val xs = FloatArray(4); val ys = FloatArray(4); val zs = FloatArray(4)
        var nx = 0f; var ny = 0f; var nz = 0f; var hour = 0
    }

    private val faces = ArrayList<Face>(256)

    /**
     * The faces a frame makes (a few hundred, kept until its glow is drawn), made once and used
     * again every frame: the room runs at the display's rate for as long as it is open.
     */
    private val facePool = ArrayList<Face>(512)
    private var facesUsed = 0

    private fun newFace(): Face = (facePool.getOrNull(facesUsed) ?: Face().also { facePool.add(it) }).also { facesUsed++ }

    /** The rods in the order they are drawn, far first, and the order itself: made once. */
    private class Rod(val k: Int) { var depth = 0f }
    private val rodOrder = Array(12) { Rod(it) }

    /**
     * The clock's wheel for this frame: face-on along the tunnel's axis with 12 up, the hour's rod
     * the axle it turns on, once a minute (6 degrees a second, face-on at :00 and :30). Each rod's
     * faces are built and drawn back to front, the orbs between those behind the hub and those before it.
     */
    private fun rods(f: Float, clock: Clock, orbs: (Ps2Gl.Target, Ps2Gl.Target) -> Unit) {
        val hourK = clock.hour % 12
        val split = 46f - 26f * (clock.minute + clock.second / 60f) / 60f
        // The hands ease toward the time a tenth of the way a frame, as the BIOS's do: a degree
        // behind as they run, and a quick swing when the time jumps (Clock Adjustment's).
        val df = f - easedAt
        if (easedHour.isNaN() || df < 0f || df > 600f) {
            easedHour = hourK * 30f * DEG; easedTurn = -6f * clock.second * DEG
        } else if (df > 0f) {
            val k = 1f - 0.9f.pow(df)
            easedHour = easeAngle(easedHour, hourK * 30f * DEG, k)
            easedTurn = easeAngle(easedTurn, -6f * clock.second * DEG, k)
        }
        easedAt = f
        // The wheel's own axes after the turn: up (12), right (3) and its normal.
        val ha = easedHour
        val ax = cos(ha) * UP[0] + sin(ha) * RIGHT[0]
        val ay = cos(ha) * UP[1] + sin(ha) * RIGHT[1]
        val az = cos(ha) * UP[2] + sin(ha) * RIGHT[2]
        val turn = easedTurn
        val ct = cos(turn); val st = sin(turn)
        fun turned(v: FloatArray, out: FloatArray) {
            val d = v[0] * ax + v[1] * ay + v[2] * az
            val cx = ay * v[2] - az * v[1]; val cy = az * v[0] - ax * v[2]; val cz = ax * v[1] - ay * v[0]
            out[0] = v[0] * ct + cx * st + ax * d * (1 - ct)
            out[1] = v[1] * ct + cy * st + ay * d * (1 - ct)
            out[2] = v[2] * ct + cz * st + az * d * (1 - ct)
        }
        turned(UP, wUp); turned(RIGHT, wRight); turned(NORMAL, wNormal)
        val roll = (40.184f + ROLL_RATE * (f - 900f)) * DEG
        for (rod in rodOrder) {
            val a = rod.k * 30f * DEG
            rod.depth = HUB_Z + 33f * (cos(a) * wUp[2] + sin(a) * wRight[2])
        }
        java.util.Arrays.sort(rodOrder, FAR_FIRST)
        facesUsed = 0
        var orbsDone = false
        for (rod in rodOrder) {
            if (!orbsDone && rod.depth < HUB_Z) { drawOrbs(orbs); orbsDone = true }
            faces.clear()
            if (rod.k == hourK) {
                prism(rod.k, 20f, split, roll, hour = 1, bevel = false)
                prism(rod.k, split, 46f, roll, hour = 2, bevel = true)
            } else {
                prism(rod.k, 20f, 46f, roll, hour = 0, bevel = true)
            }
            drawRod(f)
        }
        if (!orbsDone) drawOrbs(orbs)
    }

    private val wUp = FloatArray(3)
    private val wRight = FloatArray(3)
    private val wNormal = FloatArray(3)

    /** The hands as drawn: the hour rod's direction and the wheel's turn about it (radians), as of frame [easedAt]. */
    private var easedHour = Float.NaN
    private var easedTurn = 0f
    private var easedAt = 0f

    /** [from] moved [k] of the way to [to], the shorter way round. */
    private fun easeAngle(from: Float, to: Float, k: Float): Float {
        val turn = 2f * PI.toFloat()
        var d = (to - from) % turn
        if (d > PI) d -= turn
        if (d < -PI) d += turn
        return from + d * k
    }

    private fun drawOrbs(orbs: (Ps2Gl.Target, Ps2Gl.Target) -> Unit) {
        orbs(frame, copy)
        // The orbs' depths go: the cubes after the softening keep the depth they were made with.
        frame.bind()
        GLES30.glClearDepthf(0f)
        GLES30.glClear(GLES30.GL_DEPTH_BUFFER_BIT)
    }

    /**
     * A hexagonal glass prism along the spoke (ux, uy) from [a0] to [a1], circumradius 2.6, rolled by
     * [roll]; with [bevel] its outer end narrows to a 2.34 hexagon over 0.4 of every 26 of its length.
     */
    private fun prism(k: Int, a0: Float, a1: Float, roll: Float, hour: Int, bevel: Boolean) {
        // The spoke, and the cross-section's axes: the side in the wheel's plane and the wheel's normal.
        val a = k * 30f * DEG
        val ux = cos(a) * wUp[0] + sin(a) * wRight[0]; val uy = cos(a) * wUp[1] + sin(a) * wRight[1]; val uz = cos(a) * wUp[2] + sin(a) * wRight[2]
        val sx = -sin(a) * wUp[0] + cos(a) * wRight[0]; val sy = -sin(a) * wUp[1] + cos(a) * wRight[1]; val sz = -sin(a) * wUp[2] + cos(a) * wRight[2]
        val tip = a1 + 0.4f * (a1 - a0) / 26f
        fun corner(along: Float, r: Float, j: Int, out: FloatArray) {
            val b = roll + 60f * j * DEG
            val cs = cos(b) * r; val sn = sin(b) * r
            out[0] = HUB_X + ux * along + sx * cs + wNormal[0] * sn
            out[1] = HUB_Y + uy * along + sy * cs + wNormal[1] * sn
            out[2] = HUB_Z + uz * along + sz * cs + wNormal[2] * sn
        }
        val q = Array(4) { FloatArray(3) }
        fun quad(a: FloatArray, b: FloatArray, c: FloatArray, d: FloatArray) {
            // Outward normal from the corners' cross product; the faces are wound consistently.
            val e1x = b[0] - a[0]; val e1y = b[1] - a[1]; val e1z = b[2] - a[2]
            val e2x = d[0] - a[0]; val e2y = d[1] - a[1]; val e2z = d[2] - a[2]
            var nx = e1y * e2z - e1z * e2y; var ny = e1z * e2x - e1x * e2z; var nz = e1x * e2y - e1y * e2x
            val l = sqrt(nx * nx + ny * ny + nz * nz).coerceAtLeast(1e-9f); nx /= l; ny /= l; nz /= l
            val fc = newFace()
            fc.xs[0] = a[0]; fc.xs[1] = b[0]; fc.xs[2] = c[0]; fc.xs[3] = d[0]
            fc.ys[0] = a[1]; fc.ys[1] = b[1]; fc.ys[2] = c[1]; fc.ys[3] = d[1]
            fc.zs[0] = a[2]; fc.zs[1] = b[2]; fc.zs[2] = c[2]; fc.zs[3] = d[2]
            fc.nx = nx; fc.ny = ny; fc.nz = nz; fc.hour = hour
            faces.add(fc)
        }
        for (j in 0 until 6) {
            corner(a0, 2.6f, j, q[0]); corner(a1, 2.6f, j, q[1]); corner(a1, 2.6f, j + 1, q[2]); corner(a0, 2.6f, j + 1, q[3])
            quad(q[0], q[1], q[2], q[3])
            if (bevel) {
                corner(a1, 2.6f, j, q[0]); corner(tip, 2.34f, j, q[1]); corner(tip, 2.34f, j + 1, q[2]); corner(a1, 2.6f, j + 1, q[3])
                quad(q[0], q[1], q[2], q[3])
            }
        }
        // End caps as two quads each over the hexagon (corners 0-1-2-3 and 3-4-5-0).
        val capA = if (bevel) tip else a1; val capR = if (bevel) 2.34f else 2.6f
        for (half in 0..1) {
            val j0 = half * 3
            corner(capA, capR, j0, q[0]); corner(capA, capR, j0 + 1, q[1]); corner(capA, capR, j0 + 2, q[2]); corner(capA, capR, j0 + 3, q[3])
            quad(q[3], q[2], q[1], q[0])
            corner(a0, 2.6f, j0, q[0]); corner(a0, 2.6f, j0 + 1, q[1]); corner(a0, 2.6f, j0 + 2, q[2]); corner(a0, 2.6f, j0 + 3, q[3])
            quad(q[0], q[1], q[2], q[3])
        }
    }

    /**
     * A rod's base colour: the regular rods follow the room's colour cycle (1320 frames round, on the
     * BIOS's frame counter); the hour rod's inner part, the minutes still to come, is light blue
     * (166, 216, 254), and its outer part, the minutes gone, half way between the two.
     */
    private fun ambient(f: Float, hour: Int, out: FloatArray) {
        val p = (((f - 780f) % 1320f) + 1320f) % 1320f / 30f
        val i = p.toInt() % CYCLE_N; val j = (i + 1) % CYCLE_N; val t = p - p.toInt()
        for (c in 0..2) out[c] = CYCLE[i * 3 + c] + (CYCLE[j * 3 + c] - CYCLE[i * 3 + c]) * t
        when (hour) {
            1 -> { out[0] = 166f; out[1] = 216f; out[2] = 254f }
            2 -> { out[0] = (out[0] + 166f) * 0.5f; out[1] = (out[1] + 216f) * 0.5f; out[2] = (out[2] + 254f) * 0.5f }
        }
    }

    private val amb = FloatArray(3)
    /** A face's colour, filled for each face as it is drawn (read at once). */
    private val faceRgb = FloatArray(3)

    /** One rod's four passes: back faces bent through the copy, the emboss, front faces onto the frame and the copy. */
    private fun drawRod(f: Float) {
        fun facing(fc: Face): Boolean {
            val cx = (fc.xs[0] + fc.xs[2]) * 0.5f; val cy = (fc.ys[0] + fc.ys[2]) * 0.5f; val cz = (fc.zs[0] + fc.zs[2]) * 0.5f
            return fc.nx * cx + fc.ny * cy + fc.nz * cz < 0f
        }
        fun colour(fc: Face): FloatArray {
            val cx = (fc.xs[0] + fc.xs[2]) * 0.5f; val cy = (fc.ys[0] + fc.ys[2]) * 0.5f; val cz = (fc.zs[0] + fc.zs[2]) * 0.5f
            val l = sqrt(cx * cx + cy * cy + cz * cz)
            val c = abs(fc.nx * cx + fc.ny * cy + fc.nz * cz) / l
            val i = 4000f * (1f - c).pow(5)
            ambient(f, fc.hour, amb)
            faceRgb[0] = min(255f, amb[0] + i); faceRgb[1] = min(255f, amb[1] + i); faceRgb[2] = min(255f, amb[2] + i)
            return faceRgb
        }
        // Each corner samples the buffer behind it moved against the face's normal, by 1/depth.
        fun emit(fc: Face, r: Float, g: Float, b: Float) {
            for (idx in QUAD) {
                val x = fc.xs[idx]; val y = fc.ys[idx]; val z = fc.zs[idx]
                val sx = 320f + 512f * x / z; val sy = 224f + 481.40f * y / z
                val u = gl.su(sx - 1150f * fc.nx / z)
                val v = gl.sv(sy - 1040f * fc.ny / z)
                gl.g(sx, sy, 0f, 1f, u, v, r, g, b, 128f)
            }
        }
        val near = rodFaceLists.getOrNull(rodFaces.size) ?: ArrayList<Face>(64).also { rodFaceLists.add(it) }
        near.clear()
        for (fc in faces) if (facing(fc)) near.add(fc)
        rodFaces.add(near)
        // Pass 1: the far faces into the scratch, through the untinted copy.
        scratch.bind()
        for (fc in faces) if (!facing(fc)) { val c = colour(fc); emit(fc, c[0], c[1], c[2]) }
        gl.gflush(copy.tex, Ps2Gl.Gs.OFF)
        // The emboss: TEXCBUMP taken off and put back half a texel apart.
        for (pass in 0..1) {
            for (fc in faces) if (!facing(fc)) faceUv(fc, if (pass == 0) 0f else -0.512f)
            gl.gflush(bump, if (pass == 0) Ps2Gl.Gs.SUB else Ps2Gl.Gs.ADD)
        }
        // Pass 2: the near faces onto the frame through the scratch, and pass 3 into the copy at twice.
        frame.bind()
        for (fc in faces) if (facing(fc)) { val c = colour(fc); emit(fc, c[0], c[1], c[2]) }
        gl.gflush(scratch.tex, Ps2Gl.Gs.OFF)
        copy.bind()
        for (fc in faces) if (facing(fc)) emit(fc, 255f, 255f, 255f)
        gl.gflush(scratch.tex, Ps2Gl.Gs.OFF)
    }

    /** Each drawn rod's near faces, for the glow. */
    private val rodFaces = ArrayList<List<Face>>(12)
    private val rodFaceLists = ArrayList<ArrayList<Face>>(12)

    /** A face with a texture spread across it, 64 texels a side, shifted by [shift] texels, at grey [level]. */
    private fun faceUv(fc: Face, shift: Float, level: Float = 8f) {
        val uv = QUAD_UV
        for (idx in QUAD) {
            val x = fc.xs[idx]; val y = fc.ys[idx]; val z = fc.zs[idx]
            gl.g(320f + 512f * x / z, 224f + 481.40f * y / z, 0f, 1f, uv[idx * 2] + shift / 64f, uv[idx * 2 + 1] + shift / 64f, level, level, level, 128f)
        }
    }

    // ---- glow ----

    /**
     * The rods' glow, twice: each rod's outline filled from TEXCFLOW at (60, 60, 60) less TEXCBINV
     * (then TEXCBUMP) at (40, 40, 40) in a cleared scratch, the scratch then added to the frame at alpha 30.
     */
    private fun glow(f: Float) {
        for (pass in 0..1) {
            scratch.bind()
            GLES30.glClearColor(0f, 0f, 0f, 1f); GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
            for ((n, list) in rodFaces.withIndex()) {
                val fu = (43.7f + 5.3f * n + 0.3f * f) / 64f; val fv = 9.8f / 64f
                for (fc in list) for (idx in QUAD) {
                    val z = fc.zs[idx]
                    gl.g(320f + 512f * fc.xs[idx] / z, 224f + 481.40f * fc.ys[idx] / z, 0f, 1f, fu, fv, 60f, 60f, 60f, 128f)
                }
                gl.gflush(flow, Ps2Gl.Gs.OFF)
                for (fc in list) faceUv(fc, if (pass == 0) 0f else -0.512f, 40f)
                gl.gflush(if (pass == 0) binv else bump, Ps2Gl.Gs.SUB)
            }
            frame.bind()
            gl.gfull(128f, 128f, 128f, 30f)
            gl.gflush(scratch.tex, Ps2Gl.Gs.ADD)
        }
        rodFaces.clear()
    }

    // ---- softening ----

    /**
     * Five passes through the 320 x 150 buffer and back, each 2 x 1 smaller than the last (the BIOS's
     * own sizes), their bilinear filtering softening all but the cubes and the text. The GS samples a
     * pixel at its top-left corner and GL at its centre, so each pass's texture coordinates move back
     * half a pixel's worth to read the same texels.
     *
     * The passes run at the console's own size: the frame, drawn sharper at the scene's scale, is
     * first brought down to one field (four bilinear taps a quarter each, so a line a console pixel
     * wide keeps its weight), and the last pass goes straight back up into the frame. At the scene's
     * scale itself they blurred that much less, and the orbs' trails stayed hard lines.
     *
     * Each pass keeps whole steps as the GS does, its filtered texel cut down, never rounded: ten
     * cuts eat the faint edge of the orbs' glow, which rounded passes kept as a pale haze.
     */
    private fun soften() {
        // In the BIOS's units: the frame's width, and the small buffer's (half of it). Down the frame,
        // its rows from [Ps2Gl.top] (the console's 448, its field of 224 and the small buffer's 150,
        // or as many more as a taller frame has, in the same proportion).
        val fw = gl.frameW; val sw = fw / 2f; val x0 = gl.left; val n = gl.scale
        val fh = gl.frameH; val y0 = gl.top; val field = gl.fieldH; val sh = smallRows()
        mid.bind()
        GLES30.glClearColor(0f, 0f, 0f, 0f); GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        // Each tap reads two of the scene's pixels across (bilinear), set (n - 2) / 2 of them either
        // way of the field pixel's middle, so the four together cover the n x n that make it up
        // (at a scale of 2 or less, one tap in the middle already does).
        val t = max(0f, (n - 2f) / (2f * n))
        for (k in 0 until 4) {
            val ox = if (k and 1 == 0) -t else t; val oy = if (k and 2 == 0) -t else t
            gl.gsprite(x0, y0, x0 + fw, y0 + fh, ox / fw, 1f - oy / field, (fw + ox) / fw, 1f - (field + oy) / field, 128f, 128f, 128f, 128f)
            gl.gflush(frame.tex, Ps2Gl.Gs.ADD_FIX, fix = 32)
        }
        for (i in 0 until 5) {
            val w = sw - 0.75f - 2f * i; val h = sh - 0.75f - i
            small.bind()
            var du = fw / w * 0.5f; var dv = (field - 1f) / h * 0.5f
            gl.gsprite(x0, y0, x0 + w * 2f, y0 + h * fh / sh, (0.5f - du) / fw, 1f - (0.5f - dv) / field, (fw + 0.5f - du) / fw, 1f - (field - 0.5f - dv) / field,
                128f, 128f, 128f, 128f)
            gl.gflush(mid.tex, Ps2Gl.Gs.OFF, whole = true)
            // Back into the field, and from the last pass into the frame at the scene's scale (its
            // pixels that much smaller, so the half-pixel shift is too).
            val last = i == 4
            val m = if (last) n else 1f
            if (last) frame.bind() else mid.bind()
            du = w / fw * 0.5f / m; dv = h / (field - 1f) * 0.5f / m
            gl.gsprite(x0, y0, x0 + fw, y0 + fh - 2f, (0.5f - du) / sw, 1f - (0.5f - dv) / sh, (w + 0.5f - du) / sw, 1f - (h + 0.5f - dv) / sh,
                128f, 128f, 128f, 128f)
            gl.gflush(small.tex, Ps2Gl.Gs.OFF, whole = true)
        }
    }

    /** The small buffer's rows: the BIOS's 150 to a 448-row frame, as many more to a taller one. */
    private fun smallRows(): Float = Math.round(150f * gl.frameH / 448f).toFloat()

    // ---- the cubes ----

    private val cubeX = FloatArray(8); private val cubeY = FloatArray(8); private val cubeZ = FloatArray(8)

    /**
     * The five glass cubes, each turned by Rx(a) Ry(a) Rz(a) with a = (30 (f - 425) + 7000 place) / 65536
     * of a turn: back faces bent through the frame, the emboss, darkened into the copy with the back
     * faces cut black, the front faces through it, then the sheen and the composite onto the frame.
     */
    private fun cubes(f: Float, st: Stage) {
        val shown = st.cubes
        scratch.bind()
        for (slot in 0 until min(5, shown)) { place(f, slot, st); cube(slot, st.blue[slot]) }
        // Sheen: TEXCREFA over each cube's front faces, then the scratch added into the copy, the copy onto the frame.
        scratch.bind()
        GLES30.glClearColor(0f, 0f, 0f, 0f); GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        for (slot in 0 until min(5, shown)) {
            place(f, slot, st)
            for (face in 0 until 6) {
                if (!cubeFacing(face)) continue
                val idx = CUBE_FACES[face]
                for (s in QUAD) {
                    val c = idx[s]
                    gl.g(320f + 512f * cubeX[c] / cubeZ[c], 224f + 481.40f * cubeY[c] / cubeZ[c], 0f, 1f,
                        0.5f + 0.45f * nX(face) + (if (s == 1 || s == 2) 0.12f else -0.12f), 0.5f + 0.45f * nY(face) + (if (s >= 2) 0.12f else -0.12f),
                        120f, 120f, 120f, 128f)
                }
            }
        }
        gl.gflush(refa, Ps2Gl.Gs.OFF)
        // The same faces once more adding nothing but writing alpha 128: the mask the copy is laid on by.
        for (slot in 0 until min(5, shown)) {
            place(f, slot, st)
            for (face in 0 until 6) {
                if (!cubeFacing(face)) continue
                val idx = CUBE_FACES[face]
                for (s in QUAD) { val c = idx[s]; gl.g(320f + 512f * cubeX[c] / cubeZ[c], 224f + 481.40f * cubeY[c] / cubeZ[c], 0f, 1f, 0f, 0f, 0f, 0f, 0f, 128f) }
            }
        }
        gl.gflush(0, Ps2Gl.Gs.ADD)
        copy.bind()
        gl.gfull()
        gl.gflush(scratch.tex, Ps2Gl.Gs.ADD)
        frame.bind()
        gl.gfull()
        gl.gflush(copy.tex, Ps2Gl.Gs.BLEND)
    }

    private val faceNormal = FloatArray(18)
    /** A cube face's glass colour, filled for each face as it is drawn. */
    private val glassRgb = FloatArray(3)

    private fun nX(face: Int) = faceNormal[face * 3]
    private fun nY(face: Int) = faceNormal[face * 3 + 1]

    private fun place(f: Float, slot: Int, st: Stage) {
        val a = ((30f * (f - 425f) + 7000f * slot) / 65536f) * TAU
        val c = cos(a); val s = sin(a)
        // Rx(a) Ry(a) Rz(a), row-major.
        val m00 = c * c; val m01 = -c * s; val m02 = s
        val m10 = s * s * c + c * s; val m11 = -s * s * s + c * c; val m12 = -s * c
        val m20 = -c * s * c + s * s; val m21 = c * s * s + s * c; val m22 = c * c
        val px = CUBE_XY[slot * 2] + st.cubeShift[slot * 2]; val py = CUBE_XY[slot * 2 + 1] + st.cubeShift[slot * 2 + 1]
        val half = CUBE_HALF * st.cubeScale[slot]
        for (i in 0 until 8) {
            val lx = if (i and 4 != 0) half else -half
            val ly = if (i and 2 != 0) half else -half
            val lz = if (i and 1 != 0) half else -half
            cubeX[i] = px + m00 * lx + m01 * ly + m02 * lz
            cubeY[i] = py + m10 * lx + m11 * ly + m12 * lz
            cubeZ[i] = CUBE_Z + m20 * lx + m21 * ly + m22 * lz
        }
        for (face in 0 until 6) {
            val axis = face shr 1; val sg = if (face and 1 == 0) -1f else 1f
            // The rotation's column for the face's axis.
            val cx = when (axis) { 0 -> m00; 1 -> m01; else -> m02 }
            val cy = when (axis) { 0 -> m10; 1 -> m11; else -> m12 }
            val cz = when (axis) { 0 -> m20; 1 -> m21; else -> m22 }
            faceNormal[face * 3] = cx * sg; faceNormal[face * 3 + 1] = cy * sg; faceNormal[face * 3 + 2] = cz * sg
        }
    }

    private fun cubeFacing(face: Int): Boolean {
        val idx = CUBE_FACES[face]
        var cx = 0f; var cy = 0f; var cz = 0f
        for (c in idx) { cx += cubeX[c]; cy += cubeY[c]; cz += cubeZ[c] }
        return faceNormal[face * 3] * cx + faceNormal[face * 3 + 1] * cy + faceNormal[face * 3 + 2] * cz < 0f
    }

    /** |n . v| for a face: the cosine between its normal and the line from the eye to its centre. */
    private fun cubeCos(face: Int): Float {
        val idx = CUBE_FACES[face]
        var cx = 0f; var cy = 0f; var cz = 0f
        for (c in idx) { cx += cubeX[c]; cy += cubeY[c]; cz += cubeZ[c] }
        val l = sqrt(cx * cx + cy * cy + cz * cz)
        return abs(faceNormal[face * 3] * cx + faceNormal[face * 3 + 1] * cy + faceNormal[face * 3 + 2] * cz) / l
    }

    /** One cube, already [place]d. */
    private fun cube(slot: Int, blue: Float) {
        fun face(face: Int, z: Float, r: Float, g: Float, b: Float, a: Float, refract: Boolean) {
            val idx = CUBE_FACES[face]
            for (s in QUAD) {
                val c = idx[s]
                val sx = 320f + 512f * cubeX[c] / cubeZ[c]; val sy = 224f + 481.40f * cubeY[c] / cubeZ[c]
                val u = if (refract) gl.su(sx - 22.5f * nX(face) + 6.1f) else 0f
                val v = if (refract) gl.sv(sy - 22.4f * nY(face)) else 0f
                gl.g(sx, sy, z, 1f, u, v, r, g, b, a)
            }
        }
        // The glass's colour for a face: grey 100 rising to white toward the edge (Schlick's (1 - cos)^5);
        // the focused cube's blue (0, 150, 200) the same way.
        fun glass(face: Int, out: FloatArray) {
            val i = 4000f * (1f - cubeCos(face)).pow(5)
            out[0] = min(255f, 100f * (1f - blue) + i)
            out[1] = min(255f, 100f + 50f * blue + i)
            out[2] = min(255f, 100f + 100f * blue + i)
        }
        val col = glassRgb
        // 1: back faces into the scratch, bent through the frame as it stands.
        scratch.bind()
        for (fc in 0 until 6) if (!cubeFacing(fc)) { glass(fc, col); face(fc, Z_FRONT, col[0], col[1], col[2], 128f, true) }
        gl.gflush(frame.tex, Ps2Gl.Gs.OFF, ct24 = true, zt = Ps2Gl.Zt.ALWAYS)
        // 2: the emboss.
        for (pass in 0..1) {
            for (fc in 0 until 6) if (!cubeFacing(fc)) cubeFaceUv(fc, if (pass == 0) 0.64f else 0f)
            gl.gflush(bump, if (pass == 0) Ps2Gl.Gs.SUB else Ps2Gl.Gs.ADD)
        }
        // 3-4: the copy darkened by (1 - cos)^2 over the back faces, then those faces cut black where nearer.
        copy.bind()
        for (fc in 0 until 6) if (!cubeFacing(fc)) {
            val d = 100f * (1f - cubeCos(fc)).let { it * it }
            face(fc, Z_FRONT, d * (1f - blue), d * (1f - blue) + d * 1.5f * blue, d * (1f - blue) + d * 2f * blue, 128f, false)
        }
        gl.gflush(0, Ps2Gl.Gs.BLEND, zt = Ps2Gl.Zt.ALWAYS)
        for (fc in 0 until 6) if (cubeFacing(fc)) face(fc, Z_BACK, 0f, 0f, 0f, 128f, false)
        gl.gflush(0, Ps2Gl.Gs.OFF, zt = Ps2Gl.Zt.GREATER)
        // 5: the copy's left half added into the scratch.
        scratch.bind()
        gl.gsprite(gl.left, gl.top, 320f, gl.top + gl.frameH, 0f, 1f, gl.su(320f), 0f, 128f, 128f, 128f, 128f)
        gl.gflush(copy.tex, Ps2Gl.Gs.ADD)
        // 6-7: the front faces into the copy through the scratch, and the emboss again.
        copy.bind()
        for (fc in 0 until 6) if (cubeFacing(fc)) { glass(fc, col); face(fc, Z_FRONT, col[0], col[1], col[2], 128f, true) }
        gl.gflush(scratch.tex, Ps2Gl.Gs.OFF)
        for (pass in 0..1) {
            for (fc in 0 until 6) if (cubeFacing(fc)) cubeFaceUv(fc, if (pass == 0) 0.64f else 0f)
            gl.gflush(bump, if (pass == 0) Ps2Gl.Gs.ADD else Ps2Gl.Gs.SUB)
        }
    }

    private fun cubeFaceUv(face: Int, shift: Float) {
        val idx = CUBE_FACES[face]
        val uv = QUAD_UV
        for (s in QUAD) {
            val c = idx[s]
            gl.g(320f + 512f * cubeX[c] / cubeZ[c], 224f + 481.40f * cubeY[c] / cubeZ[c], 0f, 1f,
                uv[s * 2] + shift / 64f, uv[s * 2 + 1] + shift / 64f, 8f, 8f, 8f, 128f)
        }
    }

    private companion object {
        const val TAU = (2.0 * PI).toFloat()
        const val DEG = (PI / 180.0).toFloat()

        /** Tunnel: ring 0's centre, the step to the next ring (1250 long), and the ring basis (down, right). */
        const val T0X = -1817.463f; const val T0Y = 381.322f; const val T0Z = 12465.931f
        const val TSX = -180.70f; const val TSY = 38.15f; const val TSZ = 1236.30f
        const val E1X = -0.00012f; const val E1Y = 0.99952f; const val E1Z = -0.0309f
        const val E2X = 0.9895f; const val E2Y = 0.00459f; const val E2Z = 0.14448f
        /**
         * The rings drawn: the console's run from -6, which fills its 4:3 picture; three nearer ones
         * carry the walls out to the edges of a wider screen, shaded on as the nearest are.
         */
        const val FIRST_RING = -9
        const val LAST_RING = 19
        /** Each ring's brightness and its cyan, near to far, as the console shades them (the first three carried on from them). */
        val RING_BASE = floatArrayOf(214.0f, 200.0f, 186.0f, 172.0f, 157.0f, 143.0f, 129.0f, 121.0f, 114.0f, 100.0f, 93.0f, 85.03f, 78.0f, 78.0f, 71.0f, 64.0f, 64.0f,
            57.0f, 57.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f, 50.0f)
        val RING_TINT = floatArrayOf(22f, 20f, 18f, 16f, 14f, 12f, 10f, 10f, 9f, 6f, 5f, 5f, 4f, 4f, 3f, 2f, 2f, 1f, 1f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f)

        /** The clock's hub, and how fast the rods roll on their own axes (degrees a frame). */
        const val HUB_X = -10.44f; const val HUB_Y = -0.012f; const val HUB_Z = 102.985f
        const val ROLL_RATE = 0.41993f
        /** The wheel face-on: its normal along the tunnel's axis, 12 o'clock up and 3 o'clock right. */
        val NORMAL = floatArrayOf(-0.14456f, 0.03052f, 0.98904f)
        val UP = floatArrayOf(-0.00441f, -0.99954f, 0.03020f)
        val RIGHT = floatArrayOf(0.98952f, 0.00001f, 0.14463f)
        /** The room's colour cycle every 30 frames from frame 780 (it repeats every 1320). */
        val CYCLE = floatArrayOf(
            68f, 47f, 102f, 66f, 49f, 100f, 62f, 53f, 96f, 59f, 56f, 96f, 56f, 59f, 96f, 52f, 63f, 96f, 49f, 66f, 96f, 46f, 69f, 96f,
            45f, 72f, 97f, 48f, 73f, 100f, 51f, 73f, 103f, 51f, 73f, 107f, 51f, 73f, 110f, 51f, 74f, 112f, 51f, 78f, 113f, 51f, 81f, 113f,
            51f, 84f, 113f, 51f, 88f, 113f, 51f, 91f, 113f, 51f, 94f, 113f, 51f, 98f, 113f, 51f, 101f, 113f, 51f, 104f, 113f, 51f, 108f, 113f,
            51f, 111f, 113f, 49f, 109f, 111f, 45f, 105f, 107f, 45f, 102f, 104f, 45f, 99f, 102f, 45f, 95f, 102f, 45f, 92f, 102f, 45f, 89f, 102f,
            45f, 85f, 102f, 47f, 83f, 102f, 50f, 80f, 102f, 54f, 76f, 102f, 57f, 73f, 102f, 60f, 70f, 102f, 64f, 66f, 102f, 67f, 63f, 102f,
            68f, 60f, 102f, 68f, 56f, 102f, 68f, 53f, 102f, 68f, 50f, 102f,
        )
        val CYCLE_N = CYCLE.size / 3

        /** The cubes: their places at depth 100 (only the angle they subtend matters), and half an edge. */
        val CUBE_XY = floatArrayOf(-24.203f, -24.201f, -47.345f, -11.583f, -22.64f, -0.55f, -45.77f, 12.60f, -23.675f, 24.156f)
        const val CUBE_Z = 100f
        const val CUBE_HALF = 5.557f
        /** The cubes' constant depths: their faces, and the back faces' black cut drawn one step further. */
        const val Z_FRONT = 0.5f
        const val Z_BACK = 0.5001f

        /** The main menu's veil: its window's centre, where it starts to darken and where it is full, in frame pixels. */
        const val VEIL_X = 266f
        const val VEIL_Y = 224f
        const val VEIL_IN = 74f
        const val VEIL_OUT = 111f
        const val VEIL_FAR = 2000f

        /** A quad's corners as two triangles. */
        val QUAD = intArrayOf(0, 1, 3, 1, 2, 3)

        /** A quad's corners' texture coordinates, a whole texture across it. */
        val QUAD_UV = floatArrayOf(0f, 0f, 1f, 0f, 1f, 1f, 0f, 1f)

        /** Rods far first, by their depth; level ones in the clock's order, as a fresh sort of them would leave them. */
        private val FAR_FIRST = Comparator<Rod> { a, b -> b.depth.compareTo(a.depth).takeIf { it != 0 } ?: a.k.compareTo(b.k) }
        /** Each cube face's corners (bit 2 = x, bit 1 = y, bit 0 = z), faces -x, +x, -y, +y, -z, +z. */
        val CUBE_FACES = arrayOf(
            intArrayOf(0, 1, 3, 2), intArrayOf(4, 6, 7, 5),
            intArrayOf(0, 4, 5, 1), intArrayOf(2, 3, 7, 6),
            intArrayOf(0, 2, 6, 4), intArrayOf(1, 5, 7, 3),
        )
    }
}
