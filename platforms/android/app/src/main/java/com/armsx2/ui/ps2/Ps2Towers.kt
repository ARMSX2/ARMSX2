package com.armsx2.ui.ps2

import kotlin.math.max
import kotlin.math.min

/**
 * The startup's towers: one for every game the console has started, standing on a grid under the
 * cubes and growing with each start, as the BIOS builds them from the play history ([Ps2History]).
 *
 * Laid out as the OSD lays them: each of the history's 21 places owns six cells of a 14 x 9 grid;
 * a game's first tower stands in its first cell, and every tenth start from the 14th sets another of
 * its six going. A new game's block hangs over its cell, a step lower with each start, stands on
 * the ground from the fourth and then rises a step a start to its full height at the 13th; each
 * later tower grows a step a start from the ground. Nothing moves but the camera: a hanging block
 * is where the console's history puts it from the scene's first frame to its last, as the BIOS
 * draws it. Square towers of TEXOWAL0 panels, each face the whole texture, the top
 * lit and the sides from half as bright at the top to black at the ground, in the cubes' scene and
 * camera (half a cube's edge = 1), where the BIOS's own frames put them.
 */
internal class Ps2Towers(private val gl: Ps2Gl, bios: Ps2Bios) {
    private val wall = bios.texture("TEXOWAL0")?.let { gl.texture(it, mipmap = true) } ?: 0

    private class Tower(
        val cx: Float, val cy: Float,
        /** The top's depth with the block landed (g = 1), and the height of the block or tower. */
        val ground: Float, val length: Float,
        /** How far a block hangs above the ground (0 for a standing tower), and its top's light (GS scale). */
        val lift: Float, val light: Float,
    )

    private var towers: List<Tower> = emptyList()
    private var built = -1

    private fun build() {
        val rev = Ps2History.revision
        if (rev == built) return
        built = rev
        val out = ArrayList<Tower>()
        for ((slot, e) in Ps2History.entries().withIndex()) {
            if (e == null) continue
            for (bit in 0 until 6) {
                val g: Float
                val h: Float
                when {
                    bit == e.shift -> {
                        val i = if (e.count < 14) e.count else (e.count - 14) % 10 + 4
                        g = G[i.coerceIn(0, 13)]; h = H[i.coerceIn(0, 13)]
                    }
                    (e.mask shr bit) and 1 != 0 -> { g = 1f; h = 1f }
                    else -> continue
                }
                val a = CELLS[(slot * 6 + bit) * 2]
                val b = CELLS[(slot * 6 + bit) * 2 + 1]
                var dx = 0f; var dz = 0f
                for (k in JITTER.indices step 4) if (JITTER[k].toInt() == a && JITTER[k + 1].toInt() == b) { dx = JITTER[k + 2]; dz = JITTER[k + 3] }
                // The cell's place on the OSD's grid, and where the BIOS's frames put it in the scene.
                val ox = 4f * (X0 + 1.3f * a + dx + 4.8f)
                val oy = 4f * (Y0 - 1.3f * b - 6.5f)
                val cx = AXX * ox + AXY * oy + BX
                val cy = AYX * ox + AYY * oy + BY
                val length = max(3f, 30f * h)
                val ground = S * (6f * (Z0 + dz) + 30f - length) + DEPTH
                // Its light: a share of full brightness for each cell, as tall as the tower is.
                val r = ((a * 73 + b * 151 + 37) * 0x9E3779B1.toInt()).ushr(8) / 16777216f
                // A new game's block hangs 15 (1 - g) of the OSD's units over where it will stand:
                // 9 after one start, 6 after two, 3 after three, as the BIOS's frames measure it.
                out += Tower(cx, cy, ground, length, S * 15f * (1f - g), if (g < 1f) 64f * r + 24f else 255f * r * h + 4f)
            }
        }
        // Far tops first: nearer towers paint over them.
        towers = out.sortedByDescending { it.ground - it.lift }
    }

    private val wx = FloatArray(8)
    private val wy = FloatArray(8)
    private val wz = FloatArray(8)

    /**
     * Draws the towers into the bound target, seen by the cubes' camera: flown [travel] into the
     * scene and rolled by ([cr], [sr]).
     */
    fun draw(travel: Float, cr: Float, sr: Float) {
        if (wall == 0) return
        build()
        if (towers.isEmpty()) return
        val ux = UX; val uy = UY; val vx = VX; val vy = VY
        for (t in towers) {
            val top = t.ground - t.lift
            val base = top + S * t.length
            if (base - travel < NEAR) continue
            // Corners: bit 0 = +u, bit 1 = +v, bit 2 = the ground end; into the camera's space.
            for (i in 0 until 8) {
                val su = if (i and 1 != 0) HALF else -HALF
                val sv = if (i and 2 != 0) HALF else -HALF
                val x = t.cx + ux * su + vx * sv
                val y = t.cy + uy * su + vy * sv
                wx[i] = x * cr - y * sr; wy[i] = x * sr + y * cr
                wz[i] = (if (i and 4 != 0) base else top) - travel
            }
            val lit = t.light
            val side = lit * 0.55f
            // The four sides that face the camera, the whole texture down each: lit at the top, black at the ground.
            for (s in 0 until 4) {
                val c = SIDES[s]
                val nx0 = if (s < 2) (if (s == 0) -ux else ux) else (if (s == 2) -vx else vx)
                val ny0 = if (s < 2) (if (s == 0) -uy else uy) else (if (s == 2) -vy else vy)
                val nx = nx0 * cr - ny0 * sr; val ny = nx0 * sr + ny0 * cr
                val mx = (wx[c[0]] + wx[c[1]]) * 0.5f; val my = (wy[c[0]] + wy[c[1]]) * 0.5f
                if (nx * mx + ny * my >= 0f) continue
                quad(c[0], c[1], c[1] or 4, c[0] or 4, side, side, 0f, 0f, sideUv = true)
            }
            // The top, facing the camera.
            quad(0, 1, 3, 2, lit, lit, lit, lit, sideUv = false)
        }
        gl.gflush(wall, Ps2Gl.Gs.OFF)
    }

    private val px = FloatArray(8)
    private val py = FloatArray(8)
    private val pz = FloatArray(8)
    private val pu = FloatArray(8)
    private val pv = FloatArray(8)
    private val pl = FloatArray(8)
    private val qx = FloatArray(8)
    private val qy = FloatArray(8)
    private val qz = FloatArray(8)
    private val qu = FloatArray(8)
    private val qv = FloatArray(8)
    private val ql = FloatArray(8)

    /**
     * One face from corners [c0]..[c3] (in order round it) with their lights, cut at the near plane
     * and laid as a fan. Each face takes the whole texture (texels 17 to 273 of 256, held at the
     * edge): a side along its length, the top across it.
     */
    private fun quad(c0: Int, c1: Int, c2: Int, c3: Int, l0: Float, l1: Float, l2: Float, l3: Float, sideUv: Boolean) {
        val cs = intArrayOf(c0, c1, c2, c3)
        val ls = floatArrayOf(l0, l1, l2, l3)
        for (k in 0 until 4) {
            px[k] = wx[cs[k]]; py[k] = wy[cs[k]]; pz[k] = wz[cs[k]]; pl[k] = ls[k]
            // Sides: down the length u and across v, as the BIOS lays them; the top: its two edges.
            val across = if (k == 1 || k == 2) UV1 else UV0
            val down = if (k >= 2) UV1 else UV0
            pu[k] = if (sideUv) down else across
            pv[k] = if (sideUv) across else down
        }
        // Cut against the near plane.
        var n = 0
        for (k in 0 until 4) {
            val j = (k + 1) % 4
            val inK = pz[k] >= NEAR; val inJ = pz[j] >= NEAR
            if (inK) { qx[n] = px[k]; qy[n] = py[k]; qz[n] = pz[k]; qu[n] = pu[k]; qv[n] = pv[k]; ql[n] = pl[k]; n++ }
            if (inK != inJ) {
                val s = (NEAR - pz[k]) / (pz[j] - pz[k])
                qx[n] = px[k] + (px[j] - px[k]) * s; qy[n] = py[k] + (py[j] - py[k]) * s; qz[n] = NEAR
                qu[n] = pu[k] + (pu[j] - pu[k]) * s; qv[n] = pv[k] + (pv[j] - pv[k]) * s; ql[n] = pl[k] + (pl[j] - pl[k]) * s
                n++
            }
        }
        if (n < 3) return
        for (k in 1 until n - 1) {
            vertex(0); vertex(k); vertex(k + 1)
        }
    }

    private fun vertex(k: Int) {
        val z = qz[k]
        gl.g(320f + 512f * qx[k] / z, 224f + 481.4f * qy[k] / z, 0f, z, qu[k], qv[k], ql[k], ql[k], ql[k], 128f)
    }

    private companion object {
        /** Each of the history's 21 places' six cells (column, row), from the OSD (0x289160). */
        val CELLS = intArrayOf(
            0, 0, 0, 1, 0, 2, 0, 3, 1, 0, 1, 1, 1, 2, 2, 0, 2, 1, 2, 2, 3, 0, 4, 0,
            4, 1, 5, 0, 5, 1, 6, 0, 6, 1, 6, 2, 7, 0, 7, 1, 8, 0, 8, 1, 8, 2, 8, 3,
            9, 0, 9, 1, 10, 0, 10, 1, 10, 2, 11, 0, 12, 0, 12, 1, 13, 0, 13, 1, 13, 2, 13, 3,
            1, 3, 2, 3, 3, 1, 3, 2, 3, 3, 4, 2, 5, 2, 5, 3, 5, 4, 6, 3, 7, 2, 7, 3,
            9, 2, 9, 3, 9, 5, 10, 3, 10, 4, 10, 5, 11, 1, 11, 2, 11, 3, 11, 4, 12, 2, 12, 3,
            0, 4, 1, 4, 2, 4, 2, 5, 2, 6, 3, 4, 3, 5, 3, 6, 4, 3, 4, 4, 4, 5, 4, 6,
            5, 5, 5, 6, 6, 4, 6, 5, 7, 4, 7, 5, 8, 4, 8, 5, 8, 6, 9, 4, 9, 6, 9, 7,
            12, 4, 13, 4, 13, 5, 13, 6, 13, 7, 13, 8, 0, 5, 0, 6, 1, 5, 1, 6, 1, 7, 2, 7,
            0, 7, 0, 8, 1, 8, 2, 8, 3, 7, 3, 8, 4, 7, 4, 8, 5, 7, 5, 8, 6, 6, 6, 7,
            6, 8, 7, 6, 7, 7, 7, 8, 8, 7, 8, 8, 9, 8, 10, 6, 10, 7, 10, 8, 11, 7, 11, 8,
            11, 5, 11, 6, 12, 5, 12, 6, 12, 7, 12, 8,
        )

        /** The grid's cell places (0x289570): x = X0 + 1.3 column, y = Y0 - 1.3 row, z = Z0, with these cells moved (column, row, dx, dz). */
        const val X0 = -13.7428f
        const val Y0 = 11.7512f
        const val Z0 = -2.5366f
        val JITTER = floatArrayOf(
            0f, 3f, 0.6f, 0f, 0f, 4f, 0f, -4.0147f, 1f, 3f, 0.3f, 1.604f, 2f, 2f, 0f, -0.7052f,
            2f, 4f, 0f, -0.6411f, 3f, 3f, 0f, -0.8335f, 3f, 4f, 0f, -1.4749f, 3f, 8f, 0f, -0.7052f,
            4f, 3f, 0f, -2.8684f, 4f, 4f, 0f, -1.9121f, 4f, 6f, 0f, -1.0259f, 5f, 3f, 0f, -2.8727f,
            5f, 4f, 0f, -1.2825f, 5f, 6f, 0f, -1.0259f, 6f, 3f, 0f, -0.8335f, 6f, 4f, 0f, -1.9121f,
            6f, 5f, 0f, -1.2825f, 6f, 6f, 0f, 2.5061f, 7f, 4f, 0f, -1.2825f, 7f, 7f, 0f, -1.9881f,
            8f, 2f, 0f, -2.5013f, 8f, 3f, 0f, -2.0522f, 8f, 4f, 0f, -1.0259f, 8f, 5f, 0f, -2.0396f,
            8f, 6f, 0f, -0.3166f, 8f, 7f, 0f, 1.918f, 9f, 4f, 0f, -0.8284f, 9f, 5f, 0f, -0.3429f,
            10f, 2f, 0f, 3.2718f, 10f, 5f, 0f, -0.3184f, 10f, 6f, 0f, -1.73f, 11f, 3f, 0f, -0.5096f,
            11f, 4f, 0f, -1.0834f, 11f, 5f, 0f, -0.3184f, 12f, 5f, 0f, -0.6371f,
        )

        /** How far down a new game's block has come (G, 1 on the ground; it hangs 15 (1 - G) up) and how tall a tower stands (H), by its count (0x289de0, 0x289e18). */
        val G = floatArrayOf(0.2f, 0.4f, 0.6f, 0.8f, 1f, 1f, 1f, 1f, 1f, 1f, 1f, 1f, 1f, 1f)
        val H = floatArrayOf(0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1f)

        /** The grid in the scene, as the BIOS's frames put it: the OSD's units to the cubes' (fitted to 0.03). */
        const val AXX = 0.568885f
        const val AXY = 0.053103f
        const val AYX = -0.053833f
        const val AYY = 0.553534f
        const val BX = -0.008115f
        const val BY = -0.080311f
        /** Depth: the OSD's units to the cubes', and where its tops stand (fitted to 0.012). */
        const val S = 0.5714f
        const val DEPTH = 43.10285f
        /** Half a tower's side, along the grid's own axes. */
        const val HALF = 1.1128f
        val UX = AXX / kotlin.math.sqrt(AXX * AXX + AYX * AYX)
        val UY = AYX / kotlin.math.sqrt(AXX * AXX + AYX * AYX)
        val VX = AXY / kotlin.math.sqrt(AXY * AXY + AYY * AYY)
        val VY = AYY / kotlin.math.sqrt(AXY * AXY + AYY * AYY)

        /** Each side's two top corners (bits as in [draw]): -u, +u, -v, +v, wound so the ground ones follow. */
        val SIDES = arrayOf(intArrayOf(2, 0), intArrayOf(1, 3), intArrayOf(0, 1), intArrayOf(3, 2))

        const val UV0 = 17f / 256f
        const val UV1 = 273f / 256f
        const val NEAR = 0.5f
    }
}
