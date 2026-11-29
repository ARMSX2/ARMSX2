package com.armsx2.ui.ps2

import android.opengl.GLES30
import com.armsx2.memcard.Ps2Icon
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * The CD Player as the BIOS draws it, shared by the scene (the room and the cubes) and the Compose
 * screen over it (the numbers, the orb, the texts). Set by the screen, read on the GL thread.
 *
 * Its camera is the BIOS's for the CD screens: frame x = 320 + 990 X / Z, frame y = 224 + 942 Y / Z.
 * Each track is a cube 11.37 across, turned 45 degrees about the horizontal so an edge faces the eye
 * (its upper face under the number, its front face, the lit one, turned down toward the eye). The
 * tracks stand in rows of one to five, as many as the CD needs (one row for one or two tracks, two
 * columns to four, three to eight, four to fifteen, five beyond), up to four rows in sight: each row
 * lower and nearer than the one behind it, and the whole grid further off the more rows it has, as
 * the BIOS's frames measure.
 */
internal object Ps2CdScene {
    enum class Mode { LIST, PLAYER }

    /** The screen the CD Player is on or going to; [switchAt] when it set off for it (System.nanoTime), 0 if never. */
    @Volatile var mode = Mode.LIST
    @Volatile var switchAt = 0L
    /** Tracks on the CD, the one chosen in the list, and the first row in sight. */
    @Volatile var count = 0
    @Volatile var chosen = 0
    @Volatile var topRow = 0
    /** The track in the player: its cube's colour. */
    @Volatile var playerTrack = 0
    /** The room's colour (the Browser Color setting), 0 for the console's grey. */
    @Volatile var roomColour = 0

    /**
     * The open CD's cover for the player's cube (Album Covers), square; null for the BIOS's own cube.
     * [coverVersion] changes with it, so the stage makes its texture again.
     */
    @Volatile var cover: android.graphics.Bitmap? = null
        private set
    @Volatile var coverVersion = 0
        private set

    fun setCover(b: android.graphics.Bitmap?) {
        if (b === cover) return
        cover = b
        coverVersion++
    }

    /** How far the player's cube has turned, in BIOS frames of turning: it turns while a track plays. */
    @Volatile private var turnBase = 0f
    @Volatile private var turnSince = 0L

    fun setTurning(on: Boolean) {
        val now = System.nanoTime()
        if (on && turnSince == 0L) turnSince = now
        if (!on && turnSince != 0L) { turnBase += (now - turnSince) / 1e9f * FPS; turnSince = 0L }
    }

    /** Stopped: the cube stands square to the eye again, as the BIOS's does. */
    fun resetTurn() { turnBase = 0f; if (turnSince != 0L) turnSince = System.nanoTime() }

    fun turnFrames(now: Long): Float = turnBase + if (turnSince != 0L) (now - turnSince).coerceAtLeast(0L) / 1e9f * FPS else 0f

    /** BIOS frames since the last switch between the list and the player (large when none is under way). */
    fun switchFrames(now: Long): Float = if (switchAt == 0L) 1e6f else (now - switchAt).coerceAtLeast(0L) / 1e9f * FPS

    /** How far the screen is the player's: 0 the list, 1 the player, between while it changes over [SWITCH] frames. */
    fun playerWeight(now: Long): Float {
        val p = (switchFrames(now) / SWITCH).coerceIn(0f, 1f)
        return if (mode == Mode.PLAYER) p else 1f - p
    }

    const val FPS = 59.94f
    /** The change between the list and the player: the BIOS's 30 frames. */
    const val SWITCH = 30f
    const val FX = 990f
    const val FY = 942f
    const val HALF = 5.685f
    /** The player's cube, smaller, at the left, and how it comes in: from the distance along its own line of sight. */
    const val PLAYER_HALF = 5.17f
    val PLAYER_CENTRE = floatArrayOf(-18f, 1.42f, 112.17f)
    const val MAX_ROWS = 4
    private const val PITCH_X = 24.83f
    private const val ROW_DY = 17.43f
    private const val ROW_DZ = -16.88f
    /** The back row's height and depth for one to four rows (the BIOS's grid goes further off the more rows it has). */
    private val BACK_Y = floatArrayOf(-1.90f, -10.86f, -19.33f, -28.07f)
    private val BACK_Z = floatArrayOf(164.67f, 213.12f, 261.57f, 309.99f)
    private val TILT = Math.toRadians(44.78).toFloat()

    /** Columns for [n] tracks, as the BIOS lays them out. */
    fun columns(n: Int): Int = when {
        n <= 1 -> 1
        n <= 4 -> 2
        n <= 8 -> 3
        n <= 15 -> 4
        else -> 5
    }

    /** Rows in sight for [n] tracks. */
    fun rows(n: Int): Int = ceil(n / columns(n).toFloat()).toInt().coerceIn(1, MAX_ROWS)

    /** Where track [i] of [n] stands (its centre in the camera's space) with row [top] first in sight. */
    fun centre(i: Int, top: Int, n: Int, out: FloatArray) {
        val cols = columns(n)
        val r = rows(n) - 1
        val col = i % cols
        val row = i / cols - top
        out[0] = (col - (cols - 1) / 2f) * PITCH_X
        out[1] = BACK_Y[r] + row * ROW_DY
        out[2] = BACK_Z[r] + row * ROW_DZ
    }

    /** The list's cubes all stand turned the same: [m] (row-major 3 x 3) gets it. */
    fun listTurn(m: FloatArray) {
        val s = sin(TILT); val k = cos(TILT)
        m[0] = 1f; m[1] = 0f; m[2] = 0f
        m[3] = 0f; m[4] = k; m[5] = -s
        m[6] = 0f; m[7] = s; m[8] = k
    }

    /** The middle of track [i]'s upper face (under its number), or of its lit face, in the camera's space. */
    fun facePoint(i: Int, top: Int, n: Int, upper: Boolean, out: FloatArray) {
        centre(i, top, n, out)
        val s = sin(TILT); val k = cos(TILT)
        // The upper face (-y) turned: (0, -cos, -sin); the lit face (-z) turned: (0, sin, -cos).
        if (upper) { out[1] -= HALF * k; out[2] -= HALF * s } else { out[1] += HALF * s; out[2] -= HALF * k }
    }

    /**
     * A track's colour on the GS scale (its cube's lit corner): a wheel of 36 tracks, 10 degrees a
     * track, each of red, green and blue rising over 15 tracks from 55 to 183, falling over 15 back to
     * 56 and resting there for 6, a third of the wheel apart (blue at its top at track 3, green at 15,
     * red at 27), as the BIOS colours them.
     */
    fun colour(track: Int, out: FloatArray) {
        out[0] = wheel(track, 26); out[1] = wheel(track, 14); out[2] = wheel(track, 2)
    }

    private fun wheel(track: Int, peak: Int): Float {
        val d = Math.floorMod(track - peak, 36)
        return when {
            d == 0 -> 183f
            d <= 14 -> floor(56f + 128f * (15 - d) / 15f)
            d <= 21 -> 56f
            else -> floor(55f + 128f * (d - 21) / 15f)
        }
    }

    /** [x], [y], [z] (camera space) on the frame. */
    fun project(x: Float, y: Float, z: Float, out: FloatArray, at: Int = 0) {
        out[at] = 320f + FX * x / z
        out[at + 1] = 224f + FY * y / z
    }

    /** The number on a cube whose upper face is [z] away: the BIOS sizes it in sixteenths of the font's height. */
    fun numberScale(z: Float): Float = ((0.2107f + 126.8f / z) * 16f).roundToInt() / 16f

    /**
     * The player's cube turned [t] BIOS frames into a track: about all three of its axes at once, a
     * 2048th of a turn a frame each (R = Rx(-a) Ry(-a) Rz(a)), as the BIOS turns it. Into [m], row-major.
     */
    fun playerTurn(t: Float, m: FloatArray) {
        val a = t * (2.0 * Math.PI / 2048.0).toFloat()
        val c = cos(a); val s = sin(a)
        val x = floatArrayOf(1f, 0f, 0f, 0f, c, s, 0f, -s, c)
        val y = floatArrayOf(c, 0f, -s, 0f, 1f, 0f, s, 0f, c)
        val z = floatArrayOf(c, -s, 0f, s, c, 0f, 0f, 0f, 1f)
        mul(mul(x, y), z).copyInto(m)
    }

    private fun mul(a: FloatArray, b: FloatArray): FloatArray = FloatArray(9) { i ->
        val r = i / 3; val c = i % 3
        a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c]
    }

    /**
     * How near the player's cube is, 0 (out of sight) to 1 (in its place), [f] frames into a switch:
     * in, it comes from the distance along its line of sight as the BIOS's does (its size on the screen
     * growing evenly), out, the same way back.
     */
    fun playerNear(f: Float, toPlayer: Boolean): Float =
        if (toPlayer) ((f + 1.5f) / 31.5f).coerceIn(0f, 1f) else (1f - f / SWITCH).coerceIn(0f, 1f)
}

/**
 * The CD Player's room and cubes in the scene, under the Compose screen ([Ps2Room.Kind.CD]): the
 * Browser's room for the track list and the player's own (a grey running from 44 at the top to 128
 * at the bottom), each track a cube of the BIOS's own Audio CD texture (ICOIMAGE's ICOBCDDA), its
 * colour the track's with each face's light baked in at each of its nine points, as the BIOS's cube
 * carries it (the light stays with the cube as it turns).
 */
internal class Ps2CdStage(private val gl: Ps2Gl, bios: Ps2Bios) {
    private val icon: Ps2Icon? = Ps2Icon.parse(bios.resource("ICOIMAGE", "ICOBCDDA"))

    private val tex: Int = icon?.texture?.let { t ->
        val rgba = ByteArray(Ps2Icon.TEXTURE_SIZE * Ps2Icon.TEXTURE_SIZE * 4)
        fun gs(v: Int): Byte = ((Math.round(v * 31f / 255f) shl 3) and 0xFF).toByte()
        for (i in t.indices) {
            val c = t[i]
            rgba[i * 4] = gs((c shr 16) and 0xFF); rgba[i * 4 + 1] = gs((c shr 8) and 0xFF); rgba[i * 4 + 2] = gs(c and 0xFF); rgba[i * 4 + 3] = 0xFF.toByte()
        }
        gl.texture(Ps2Texture(Ps2Icon.TEXTURE_SIZE, Ps2Icon.TEXTURE_SIZE, rgba))
    } ?: 0

    val ready: Boolean get() = tex != 0

    private val c = FloatArray(3)
    private val col = FloatArray(3)
    private val m = FloatArray(9)

    fun draw(frame: Ps2Gl.Target) {
        frame.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClearDepthf(0f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT or GLES30.GL_DEPTH_BUFFER_BIT)
        val now = System.nanoTime()
        val w = Ps2CdScene.playerWeight(now)
        val colour = Ps2CdScene.roomColour
        // The list's room, the player's over it as the screen changes (the BIOS's FIX rising over 30 frames).
        if (w < 1f) room(colour)
        if (w > 0f) playerRoom(colour, w)
        if (tex == 0) return
        val n = Ps2CdScene.count
        if (w < 1f && n > 0) {
            val top = Ps2CdScene.topRow
            val cols = Ps2CdScene.columns(n)
            val first = top * cols
            val last = minOf(n, first + cols * Ps2CdScene.MAX_ROWS)
            Ps2CdScene.listTurn(m)
            val a = 128f * (1f - w)
            // Album Covers: every track's cube wears the CD's picture too, as the player's does.
            val art = coverTexture()
            for (i in first until last) {
                Ps2CdScene.centre(i, top, n, c)
                if (art != 0) {
                    cube(c, m, NEUTRAL, Ps2CdScene.HALF, a, cover = true)
                } else {
                    Ps2CdScene.colour(i, col)
                    cube(c, m, col, Ps2CdScene.HALF, a)
                }
            }
            gl.gflush(if (art != 0) art else tex, if (a < 128f) Ps2Gl.Gs.BLEND else Ps2Gl.Gs.OFF, zt = Ps2Gl.Zt.GREATER)
        }
        if (w > 0f) {
            val f = Ps2CdScene.switchFrames(now)
            val toPlayer = Ps2CdScene.mode == Ps2CdScene.Mode.PLAYER
            val near = Ps2CdScene.playerNear(f, toPlayer)
            if (near > 0.01f) {
                // Along its line of sight: the same place on the screen, nearer as it comes.
                val pc = Ps2CdScene.PLAYER_CENTRE
                c[0] = pc[0] / near; c[1] = pc[1] / near; c[2] = pc[2] / near
                // Going back it stands square, as the BIOS's does from the press.
                if (toPlayer) Ps2CdScene.playerTurn(Ps2CdScene.turnFrames(now), m) else identity(m)
                // Album Covers: the CD's own picture on every face, its true colours under the BIOS's light.
                val art = coverTexture()
                if (art != 0) {
                    cube(c, m, NEUTRAL, Ps2CdScene.PLAYER_HALF, 128f, cover = true)
                    gl.gflush(art, Ps2Gl.Gs.OFF, zt = Ps2Gl.Zt.GREATER)
                } else {
                    Ps2CdScene.colour(Ps2CdScene.playerTrack, col)
                    cube(c, m, col, Ps2CdScene.PLAYER_HALF, 128f)
                    gl.gflush(tex, Ps2Gl.Gs.OFF, zt = Ps2Gl.Zt.GREATER)
                }
            }
        }
    }

    private var coverTex = 0
    private var coverSeen = 0

    /** The cover's texture (mipmapped: it turns small and at a slant), made again here, on the scene's thread, when the cover changes; 0 for none. */
    private fun coverTexture(): Int {
        val v = Ps2CdScene.coverVersion
        if (v != coverSeen) {
            coverSeen = v
            if (coverTex != 0) {
                GLES30.glDeleteTextures(1, intArrayOf(coverTex), 0)
                coverTex = 0
            }
            Ps2CdScene.cover?.let { b ->
                val bmp = if (b.config == android.graphics.Bitmap.Config.ARGB_8888) b else b.copy(android.graphics.Bitmap.Config.ARGB_8888, false)
                val buf = java.nio.ByteBuffer.allocate(bmp.width * bmp.height * 4)
                bmp.copyPixelsToBuffer(buf)
                coverTex = gl.texture(Ps2Texture(bmp.width, bmp.height, buf.array()), mipmap = true)
            }
        }
        return coverTex
    }

    private fun identity(m: FloatArray) {
        for (i in 0 until 9) m[i] = if (i % 4 == 0) 1f else 0f
    }

    private val corner = FloatArray(24)
    private val p = FloatArray(2)

    /**
     * A cube at [centre] turned by [m], [base] its track's colour (GS scale): its faces that face the
     * eye, each as the BIOS lays one (a 3 x 3 grid of points, eight triangles about the middle, the
     * whole texture across it), each point's colour [base] less its baked light ([LIGHT]).
     */
    private fun cube(centre: FloatArray, m: FloatArray, base: FloatArray, h: Float, alpha: Float, cover: Boolean = false) {
        for (i in 0 until 8) {
            val lx = if (i and 1 != 0) h else -h
            val ly = if (i and 2 != 0) h else -h
            val lz = if (i and 4 != 0) h else -h
            corner[i * 3] = centre[0] + m[0] * lx + m[1] * ly + m[2] * lz
            corner[i * 3 + 1] = centre[1] + m[3] * lx + m[4] * ly + m[5] * lz
            corner[i * 3 + 2] = centre[2] + m[6] * lx + m[7] * ly + m[8] * lz
        }
        for (f in 0 until 6) {
            val q = FACES[f]
            // Its outward normal in the camera's space, and whether it faces the eye.
            val nx = m[0] * NORMALS[f * 3] + m[1] * NORMALS[f * 3 + 1] + m[2] * NORMALS[f * 3 + 2]
            val ny = m[3] * NORMALS[f * 3] + m[4] * NORMALS[f * 3 + 1] + m[5] * NORMALS[f * 3 + 2]
            val nz = m[6] * NORMALS[f * 3] + m[7] * NORMALS[f * 3 + 1] + m[8] * NORMALS[f * 3 + 2]
            val fx = (corner[q[0] * 3] + corner[q[2] * 3]) * 0.5f
            val fy = (corner[q[0] * 3 + 1] + corner[q[2] * 3 + 1]) * 0.5f
            val fz = (corner[q[0] * 3 + 2] + corner[q[2] * 3 + 2]) * 0.5f
            if (nx * fx + ny * fy + nz * fz >= 0f) continue
            if (cover) face(q, base, LIGHT[f], if (COVER_FLIP[f]) UV_COVER_FLIPPED else UV_COVER, UV_COVER, alpha)
            else (if (f == 0) UV_FRONT else UV_SIDE).let { uv -> face(q, base, LIGHT[f], uv, uv, alpha) }
        }
    }

    private val g = FloatArray(27)

    /** One face over corners [q] (u along q0 to q1, v along q0 to q3), its 3 x 3 points and eight triangles; [us] and [vs] its columns' and rows' texture coordinates. */
    private fun face(q: IntArray, base: FloatArray, light: IntArray, us: FloatArray, vs: FloatArray, alpha: Float) {
        for (j in 0 until 3) for (i in 0 until 3) {
            val u = i / 2f; val v = j / 2f
            for (k in 0 until 3) {
                val a = corner[q[0] * 3 + k] + (corner[q[1] * 3 + k] - corner[q[0] * 3 + k]) * u
                val b = corner[q[3] * 3 + k] + (corner[q[2] * 3 + k] - corner[q[3] * 3 + k]) * u
                g[(j * 3 + i) * 3 + k] = a + (b - a) * v
            }
        }
        // Eight triangles about the middle (point 4), as the BIOS's.
        for (t in 0 until 8) {
            val a = RIM[t]; val bb = RIM[(t + 1) % 8]
            vertex(a, base, light, us, vs, alpha); vertex(bb, base, light, us, vs, alpha); vertex(4, base, light, us, vs, alpha)
        }
    }

    private fun vertex(i: Int, base: FloatArray, light: IntArray, us: FloatArray, vs: FloatArray, alpha: Float) {
        val x = g[i * 3]; val y = g[i * 3 + 1]; val z = g[i * 3 + 2]
        if (z < 1f) return
        Ps2CdScene.project(x, y, z, p)
        val l = light[i]
        gl.g(p[0], p[1], (1f - z / 1024f).coerceIn(0f, 1f), z, us[i % 3], vs[i / 3],
            (base[0] + l).coerceIn(0f, 255f), (base[1] + l).coerceIn(0f, 255f), (base[2] + l).coerceIn(0f, 255f), alpha)
    }

    /** The player's room: grey from 44 at the top of the frame to 128 at its foot, over the list's at [w]. */
    private fun playerRoom(colour: Int, w: Float) {
        val cr = if (colour == 0) 1f else ((colour shr 16) and 0xFF) / 255f
        val cg = if (colour == 0) 1f else ((colour shr 8) and 0xFF) / 255f
        val cb = if (colour == 0) 1f else (colour and 0xFF) / 255f
        val y0 = gl.top; val y1 = gl.top + gl.frameH
        val t0 = 44f + 84f * (y0 / 448f); val t1 = 44f + 84f * (y1 / 448f)
        val l = gl.left; val r = gl.left + gl.frameW
        val a = 128f * w
        gl.g(l, y0, 0f, 1f, 0f, 0f, t0 * cr, t0 * cg, t0 * cb, a); gl.g(r, y0, 0f, 1f, 0f, 0f, t0 * cr, t0 * cg, t0 * cb, a); gl.g(l, y1, 0f, 1f, 0f, 0f, t1 * cr, t1 * cg, t1 * cb, a)
        gl.g(r, y0, 0f, 1f, 0f, 0f, t0 * cr, t0 * cg, t0 * cb, a); gl.g(l, y1, 0f, 1f, 0f, 0f, t1 * cr, t1 * cg, t1 * cb, a); gl.g(r, y1, 0f, 1f, 0f, 0f, t1 * cr, t1 * cg, t1 * cb, a)
        gl.gflush(0, if (w < 1f) Ps2Gl.Gs.BLEND else Ps2Gl.Gs.OFF)
    }

    /** The Browser's room (as [Ps2CardStage] draws it). */
    private fun room(colour: Int, lift: Int = 4) {
        fun shade(x: Float, l: Int, r: Int) = (l + (r - l) * x).toInt().coerceIn(0, 251)
        val x0 = gl.left / 640f; val x1 = (gl.left + gl.frameW) / 640f
        val cr = if (colour == 0) 1f else ((colour shr 16) and 0xFF) / 255f
        val cg = if (colour == 0) 1f else ((colour shr 8) and 0xFF) / 255f
        val cb = if (colour == 0) 1f else (colour and 0xFF) / 255f
        fun corner(x: Float, top: Boolean, out: FloatArray) {
            val v = if (top) shade(x, 172, 82) else shade(x, 122, 42)
            val b = if (top) shade(x, 172, 72) else shade(x, 122, 32)
            out[0] = ((v + lift) * cr).coerceIn(0f, 255f)
            out[1] = ((v + lift) * cg).coerceIn(0f, 255f)
            out[2] = ((b + lift) * cb).coerceIn(0f, 255f)
        }
        val tl = FloatArray(3); val tr = FloatArray(3); val bl = FloatArray(3); val br = FloatArray(3)
        corner(x0, true, tl); corner(x1, true, tr); corner(x0, false, bl); corner(x1, false, br)
        val y0 = gl.top; val y1 = gl.top + gl.frameH
        if (y0 != 0f || y1 != 448f) {
            val t0 = y0 / 448f; val t1 = y1 / 448f
            fun reach(a: FloatArray, b: FloatArray, t: Float) = FloatArray(3) { k -> (a[k] + (b[k] - a[k]) * t).coerceIn(0f, 255f) }
            val ntl = reach(tl, bl, t0); val nbl = reach(tl, bl, t1); val ntr = reach(tr, br, t0); val nbr = reach(tr, br, t1)
            ntl.copyInto(tl); nbl.copyInto(bl); ntr.copyInto(tr); nbr.copyInto(br)
        }
        val l = gl.left; val r = gl.left + gl.frameW
        gl.g(l, y0, 0f, 1f, 0f, 0f, tl[0], tl[1], tl[2], 128f); gl.g(r, y0, 0f, 1f, 0f, 0f, tr[0], tr[1], tr[2], 128f); gl.g(l, y1, 0f, 1f, 0f, 0f, bl[0], bl[1], bl[2], 128f)
        gl.g(r, y0, 0f, 1f, 0f, 0f, tr[0], tr[1], tr[2], 128f); gl.g(l, y1, 0f, 1f, 0f, 0f, bl[0], bl[1], bl[2], 128f); gl.g(r, y1, 0f, 1f, 0f, 0f, br[0], br[1], br[2], 128f)
        gl.gflush(0, Ps2Gl.Gs.OFF)
    }

    private companion object {
        /**
         * Each face's corners (bits: 1 = +x, 2 = +y, 4 = +z) as the BIOS lays its texture: u from the
         * first to the second, v from the first to the fourth. Front (-z) u +x v +y; top (-y) and
         * bottom (+y) u +x v +z; the sides u -z v +y; the back u -x v +y.
         */
        val FACES = arrayOf(
            intArrayOf(0, 1, 3, 2), // front, -z
            intArrayOf(0, 1, 5, 4), // top, -y
            intArrayOf(2, 3, 7, 6), // bottom, +y
            intArrayOf(4, 0, 2, 6), // left, -x
            intArrayOf(5, 1, 3, 7), // right, +x
            intArrayOf(5, 4, 6, 7), // back, +z
        )
        val NORMALS = floatArrayOf(0f, 0f, -1f, 0f, -1f, 0f, 0f, 1f, 0f, -1f, 0f, 0f, 1f, 0f, 0f, 0f, 0f, 1f)

        /**
         * The BIOS's light on each face, at its nine points (rows along v, then u), taken off the
         * track's colour on every channel: brightest where the front meets the left side, the side
         * turned away and the back unlit (the BIOS's frames show every face but the back; it faces
         * away from the light as the right side does).
         */
        val LIGHT = arrayOf(
            intArrayOf(-4, -12, -23, 0, -7, -23, -4, -11, -23),
            intArrayOf(-31, -35, -44, -35, -42, -52, -44, -52, -56),
            intArrayOf(-36, -39, -43, -39, -41, -46, -43, -46, -49),
            intArrayOf(-23, -12, -4, -23, -7, 0, -23, -11, -4),
            IntArray(9) { -56 },
            IntArray(9) { -56 },
        )

        /** The grid's rim, round the middle (point 4). */
        val RIM = intArrayOf(0, 1, 2, 5, 8, 7, 6, 3)

        /** Texture coordinates of a face's columns and rows: the whole texture, held off its edge as the BIOS's. */
        val UV_FRONT = floatArrayOf(1.5f / 128f, 64f / 128f, 126.5f / 128f)
        val UV_SIDE = floatArrayOf(1f / 128f, 64f / 128f, 127f / 128f)

        /**
         * A cover across a whole face; u turned round on the top and the right side, whose u and v run
         * so that the picture would read mirrored from outside (their u x v points out of the cube).
         */
        val UV_COVER = floatArrayOf(0f, 0.5f, 1f)
        val UV_COVER_FLIPPED = floatArrayOf(1f, 0.5f, 0f)
        val COVER_FLIP = booleanArrayOf(false, true, false, false, true, false)
        /** A cover's own colours: GS 128 is one, the light taken off it as off the BIOS's cube. */
        val NEUTRAL = floatArrayOf(128f, 128f, 128f)
    }
}
