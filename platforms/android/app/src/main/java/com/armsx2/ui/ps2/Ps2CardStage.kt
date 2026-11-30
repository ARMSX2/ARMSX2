package com.armsx2.ui.ps2

import android.opengl.GLES30
import com.armsx2.memcard.Ps2Icon
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

/**
 * The Browser's memory cards as the BIOS draws them: its own model of a PS2 memory card (ICOIMAGE's
 * ICOBPS2M, read from the BIOS) in 3D under the OSD's camera (frame x = 320 + 512 X / Z, frame y =
 * 224 + 481.4 Y / Z), on the Browser's room. At rest each card stands as the BIOS stands it. Flown
 * into, the chosen card turns over and grows as it comes past the eye while the camera closes in,
 * and the other card slides off; flown back out of, the room shows alone a moment and then the same
 * happens backwards, both cards coming back to their places.
 *
 * The motion is the BIOS's own, frame by frame: each card's transform per frame (a 3 x 3 and an
 * offset taking the model into the camera's space) was measured from the BIOS's draws, the model's
 * own vertices then landing where it drew them to a fraction of a pixel. The light is fixed to the
 * card, as the BIOS's is: one light and an ambient fitted to its resting card.
 */
internal class Ps2CardStage(private val gl: Ps2Gl, bios: Ps2Bios) {
    private val icon: Ps2Icon? = Ps2Icon.parse(bios.resource("ICOIMAGE", "ICOBPS2M"))

    private val tex: Int = icon?.texture?.let { t ->
        val rgba = ByteArray(Ps2Icon.TEXTURE_SIZE * Ps2Icon.TEXTURE_SIZE * 4)
        // Each 5-bit channel widened as the GS widens a 16-bit texel (shifted up three), the BIOS's
        // own texture for its cards byte for byte (checked against its texture memory).
        fun gs(v: Int): Byte = ((Math.round(v * 31f / 255f) shl 3) and 0xFF).toByte()
        for (i in t.indices) {
            val c = t[i]
            rgba[i * 4] = gs((c shr 16) and 0xFF); rgba[i * 4 + 1] = gs((c shr 8) and 0xFF); rgba[i * 4 + 2] = gs(c and 0xFF); rgba[i * 4 + 3] = 0xFF.toByte()
        }
        gl.texture(Ps2Texture(Ps2Icon.TEXTURE_SIZE, Ps2Icon.TEXTURE_SIZE, rgba))
    } ?: 0

    /** Each vertex's colour on the GS scale, the light baked in once: it stays with the card. */
    private val lit: FloatArray = icon?.let { ic ->
        val out = FloatArray(ic.vertexCount * 3)
        // The resting card's turn (its transform with the camera's halved depth undone, over its scale).
        val r = FloatArray(9) { i -> CHOSEN[i] * (if (i >= 6) 2f else 1f) / 8f }
        for (v in 0 until ic.vertexCount) {
            val nx = ic.normals[v * 3]; val ny = ic.normals[v * 3 + 1]; val nz = ic.normals[v * 3 + 2]
            var cx = r[0] * nx + r[1] * ny + r[2] * nz
            var cy = r[3] * nx + r[4] * ny + r[5] * nz
            var cz = r[6] * nx + r[7] * ny + r[8] * nz
            val l = sqrt(cx * cx + cy * cy + cz * cz).takeIf { it > 1e-6f } ?: 1f
            cx /= l; cy /= l; cz /= l
            val k = max(0f, cx * LIGHT[0] + cy * LIGHT[1] + cz * LIGHT[2])
            out[v * 3] = (AMBIENT[0] + DIFFUSE[0] * k) * ic.colors[v * 3]
            out[v * 3 + 1] = (AMBIENT[1] + DIFFUSE[1] * k) * ic.colors[v * 3 + 1]
            out[v * 3 + 2] = (AMBIENT[2] + DIFFUSE[2] * k) * ic.colors[v * 3 + 2]
        }
        out
    } ?: FloatArray(0)

    val ready: Boolean get() = icon != null && tex != 0

    /**
     * Draws the room and the cards into [frame] (its depth with it). [xs], [ys]: each card's centre
     * at rest in frame pixels (the BIOS's row is at y [ROW_Y]); [size] how large they stand (1 as the
     * BIOS stands its cards; smaller in a grid of many); [chosen] the card flown into or out of;
     * [opening] frames into the flight in (or below 0), [closing] frames into the flight back (or
     * below 0); [colour] the Browser Color setting's light for the room (0 for the console's grey).
     */
    fun draw(frame: Ps2Gl.Target, xs: FloatArray, ys: FloatArray, size: Float, chosen: Int, opening: Float, closing: Float, colour: Int) {
        frame.bind()
        GLES30.glClearColor(0f, 0f, 0f, 1f)
        GLES30.glClearDepthf(0f)
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT or GLES30.GL_DEPTH_BUFFER_BIT)
        room(colour)
        val ic = icon ?: return
        if (tex == 0) return
        val chosenRight = xs.getOrNull(chosen)?.let { it > 320f } ?: false
        for (i in xs.indices) {
            val isChosen = i == chosen
            // Which motion and how far into it: in, the chosen card's and the others' (the camera
            // closing in); back, the room alone first, then the chosen card returning, the others in place.
            val table: FloatArray
            val k: Float
            when {
                opening >= 0f -> { table = if (isChosen) CHOSEN else OTHER; k = min(opening, LAST) }
                closing >= 0f -> {
                    // The way in backwards, the other card sliding back in from the side too.
                    if (closing < BACK_WAIT) continue
                    table = if (isChosen) CHOSEN else OTHER
                    k = LAST * (1f - ((closing - BACK_WAIT) / BACK_FLY).coerceIn(0f, 1f))
                }
                else -> { table = CHOSEN; k = 0f }
            }
            // Its resting pose where the layout stands it (the BIOS's cards stand at depth 160), then
            // the motion since rest, mirrored for a chosen card on the right.
            pose(CHOSEN, 0f, false, m, t)
            t[0] = (xs[i] - 320f) * REST_Z / 512f
            // Off the BIOS's row, or smaller (a grid of many cards): its own row and size at rest,
            // easing into the BIOS's own flight as it comes at the eye, all of it there by the end.
            val into = (k / LAST).coerceIn(0f, 1f)
            val s = size + (1f - size) * into
            if (s != 1f) for (j in 0 until 9) m[j] *= s
            val dy = (ys.getOrNull(i) ?: ROW_Y) - ROW_Y
            if (dy != 0f) t[1] += dy * t[2] / 481.4f * (1f - into)
            if (k > 0f) {
                pose(table, k, chosenRight, m1, t1)
                pose(table, 0f, chosenRight, m0, t0)
                for (j in 0 until 9) m[j] += m1[j] - m0[j]
                for (j in 0 until 3) t[j] += t1[j] - t0[j]
            }
            card(ic, m, t)
        }
        GLES30.glDisable(GLES30.GL_DEPTH_TEST)
        // The haze the BIOS lays over the cards as the chosen one comes at the eye: the room's own
        // gradient twenty levels down, the frame moved toward it a little more each frame until it is
        // all there is, which is the room the saves come up in. Back out, the same backwards.
        val hk = when {
            opening >= 0f -> opening
            closing >= 0f -> if (closing < BACK_WAIT) HAZE_FULL else LAST * (1f - ((closing - BACK_WAIT) / BACK_FLY).coerceIn(0f, 1f))
            else -> 0f
        }
        val haze = max(((hk - HAZE_FROM) * HAZE_STEP).coerceIn(0f, 128f), Ps2Room.veil.coerceIn(0f, 1f) * 128f)
        if (haze > 0f) {
            room(colour, -HAZE_DOWN, haze)
        }
        // The bars above and below, as the Browser draws them over its room (none in Full Screen,
        // where the room runs on under the top bar and the hints).
        if (!Ps2Aspect.full) {
            gl.gsprite(gl.left, 0f, gl.left + gl.frameW, 56f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
            gl.gsprite(gl.left, 392f, gl.left + gl.frameW, 448f, 0f, 0f, 1f, 1f, 0f, 0f, 0f, 128f)
            gl.gflush(0, Ps2Gl.Gs.OFF)
        }
    }

    private val m = FloatArray(9)
    private val t = FloatArray(3)
    private val m0 = FloatArray(9)
    private val t0 = FloatArray(3)
    private val m1 = FloatArray(9)
    private val t1 = FloatArray(3)

    /** The transform at (fractional) frame [k] of [table], mirrored across the screen's middle when asked. */
    private fun pose(table: FloatArray, k: Float, mirror: Boolean, m: FloatArray, t: FloatArray) {
        val a = k.toInt().coerceIn(0, FRAMES - 1)
        val b = min(a + 1, FRAMES - 1)
        val f = (k - a).coerceIn(0f, 1f)
        for (i in 0 until 12) {
            val v = table[a * 12 + i] * (1f - f) + table[b * 12 + i] * f
            if (i < 9) m[i] = v else t[i - 9] = v
        }
        if (mirror) {
            // x of the camera and x of the model both turned over: the card the same way round.
            m[1] = -m[1]; m[2] = -m[2]; m[3] = -m[3]; m[6] = -m[6]
            t[0] = -t[0]
        }
    }

    private val tri = FloatArray(9)

    private fun card(ic: Ps2Icon, m: FloatArray, t: FloatArray) {
        val pos = ic.positions; val uv = ic.uvs
        var v = 0
        while (v + 2 < ic.vertexCount) {
            // The triangle in the camera's space; one reaching behind the eye is left out, as the
            // BIOS's are as the card passes it.
            var behind = false
            for (j in 0 until 3) {
                val q = v + j
                val px = pos[q * 3]; val py = pos[q * 3 + 1]; val pz = pos[q * 3 + 2]
                tri[j * 3] = m[0] * px + m[1] * py + m[2] * pz + t[0]
                tri[j * 3 + 1] = m[3] * px + m[4] * py + m[5] * pz + t[1]
                tri[j * 3 + 2] = m[6] * px + m[7] * py + m[8] * pz + t[2]
                if (tri[j * 3 + 2] < NEAR) behind = true
            }
            if (!behind) for (j in 0 until 3) {
                val q = v + j
                val cz = tri[j * 3 + 2]
                val x = 320f + 512f * tri[j * 3] / cz
                val y = 224f + 481.4f * tri[j * 3 + 1] / cz
                // Nearer is larger, as the GS keeps it.
                val z = (1f - cz / 512f).coerceIn(0f, 1f)
                gl.g(x, y, z, cz, uv[q * 2], uv[q * 2 + 1], lit[q * 3], lit[q * 3 + 1], lit[q * 3 + 2], 128f)
            }
            v += 3
        }
        gl.gflush(tex, Ps2Gl.Gs.OFF, zt = Ps2Gl.Zt.GREATER)
    }

    /**
     * The Browser's room as Compose draws it ([browserRoom]): one Gouraud quad, (172, 172, 172) at the top
     * left to (42, 42, 32) at the bottom right, four levels up for TEXBICHI's checker; lit in [colour] when set.
     */
    private fun room(colour: Int, lift: Int = 4, fix: Float = -1f) {
        fun shade(x: Float, l: Int, r: Int) = (l + (r - l) * x).toInt().coerceIn(0, 251)
        val x0 = gl.left / 640f; val x1 = (gl.left + gl.frameW) / 640f
        val cr = if (colour == 0) 1f else ((colour shr 16) and 0xFF) / 255f
        val cg = if (colour == 0) 1f else ((colour shr 8) and 0xFF) / 255f
        val cb = if (colour == 0) 1f else (colour and 0xFF) / 255f
        fun corner(x: Float, top: Boolean, out: FloatArray) {
            val v = if (top) shade(x, 172, 82) else shade(x, 122, 42)
            val b = if (top) shade(x, 172, 72) else shade(x, 122, 32)
            // Untextured, the GS's colours run 0-255.
            out[0] = ((v + lift) * cr).coerceIn(0f, 255f)
            out[1] = ((v + lift) * cg).coerceIn(0f, 255f)
            out[2] = ((b + lift) * cb).coerceIn(0f, 255f)
        }
        val tl = FloatArray(3); val tr = FloatArray(3); val bl = FloatArray(3); val br = FloatArray(3)
        corner(x0, true, tl); corner(x1, true, tr); corner(x0, false, bl); corner(x1, false, br)
        // A frame taller than the console's 448 rows: the shading runs on above and below them as
        // it runs down them.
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
        if (fix >= 0f) gl.gflush(0, Ps2Gl.Gs.LERP_FIX, fix = Math.round(fix)) else gl.gflush(0, Ps2Gl.Gs.OFF)
    }

    companion object {
        /** Frames of the flight in, from the press to the card past the eye; the saves come up after. */
        const val LAST = 22f
        private const val FRAMES = 23
        /**
         * Back out, in frames from the press: the room alone while the saves go (the BIOS fades them
         * over 9 frames and shows its room for 19 more), then the way in backwards over 23.
         */
        const val BACK_WAIT = 28f
        const val BACK_FLY = 23f
        const val BACK = BACK_WAIT + BACK_FLY
        private const val REST_Z = 160f
        /** Where the Browser's one row of cards stands (frame y of their centres), as its layout puts it. */
        const val ROW_Y = 240f

        /**
         * The haze over the cards (the BIOS's frames 952-969 of its flight in): from frame 8 its FIX
         * rises 6.7 a frame to 128 at frame 26, a gradient of the room's colours 20 levels down.
         */
        private const val HAZE_FROM = 7f
        private const val HAZE_STEP = 6.7f
        private const val HAZE_DOWN = 20
        private const val HAZE_FULL = 30f
        private const val NEAR = 2f

        /** The resting card's light: toward the light in the camera's space, its ambient and its strength (GS scale). */
        private val LIGHT = floatArrayOf(-0.586f, 0.527f, -0.616f)
        private val AMBIENT = floatArrayOf(47.9f, 48.0f, 56.3f)
        private val DIFFUSE = floatArrayOf(54.0f, 53.9f, 36.4f)

        /**
         * The chosen card's transform per frame from the press (row-major 3 x 3, then the offset), the
         * BIOS's left card; measured from its draws to frame 19, then carried on as it was going.
         */
        private val CHOSEN = floatArrayOf(
        7.9996f, 0.0001f, 0.0014f, -0.0001f, 5.6062f, -5.6908f, 0.0000f, 2.8518f, 2.8127f, -24.0069f, 5.0473f, 159.9998f,  // 0
        8.5744f, 0.3637f, 0.5160f, 0.3190f, 6.8030f, -5.5819f, -0.1782f, 2.5096f, 3.2781f, -22.4749f, 5.1261f, 151.0624f,  // 1
        9.1422f, 0.2989f, 1.1072f, 0.6288f, 7.7307f, -5.3399f, -0.4322f, 2.3672f, 3.7330f, -21.1013f, 4.5456f, 142.6610f,  // 2
        9.6622f, 0.2559f, 1.7728f, 0.8956f, 8.5978f, -4.9436f, -0.7383f, 2.2280f, 4.1665f, -19.7956f, 4.5591f, 134.7313f,  // 3
        10.1153f, 0.3774f, 2.5040f, 1.0703f, 9.6033f, -4.4325f, -1.0816f, 1.8612f, 4.5701f, -18.5307f, 4.0561f, 127.2097f,  // 4
        10.5578f, 0.7103f, 3.2753f, 1.1462f, 10.2760f, -3.7712f, -1.5271f, 1.5297f, 4.9161f, -17.3233f, 4.0506f, 120.1090f,  // 5
        11.0161f, 0.1478f, 4.0481f, 1.1283f, 11.0218f, -3.0293f, -1.9686f, 1.2408f, 5.2831f, -16.2711f, 3.5825f, 113.5270f,  // 6
        11.3795f, 0.1903f, 4.8922f, 0.9324f, 12.0659f, -2.1651f, -2.4105f, 0.9912f, 5.4921f, -15.2059f, 3.6282f, 107.1827f,  // 7
        11.6080f, 0.3884f, 5.8329f, 0.6336f, 13.0070f, -1.2710f, -2.8559f, 0.1817f, 5.6647f, -14.1927f, 3.2293f, 101.1575f,  // 8
        11.8052f, 0.1382f, 6.8204f, 0.1743f, 13.5454f, -0.2964f, -3.4022f, -0.1850f, 5.7736f, -13.3166f, 3.2174f, 95.5644f,  // 9
        11.9278f, -0.0028f, 7.8360f, -0.4819f, 14.1653f, 0.6972f, -3.9863f, -0.3788f, 5.7953f, -12.5083f, 2.8840f, 90.3297f,  // 10
        11.8400f, -0.1376f, 8.8885f, -1.2245f, 14.7544f, 1.6956f, -4.1568f, -0.6447f, 5.7503f, -11.5783f, 2.7833f, 84.8886f,  // 11
        11.8357f, -0.1448f, 9.9608f, -2.0796f, 15.1052f, 2.6023f, -4.4734f, -1.4977f, 5.5915f, -10.9239f, 2.2429f, 79.9362f,  // 12
        11.7447f, -0.2074f, 11.0634f, -3.1734f, 15.3734f, 3.4954f, -4.9526f, -2.1003f, 5.3730f, -10.3095f, 2.1296f, 75.5296f,  // 13
        11.4202f, 0.0084f, 12.1804f, -4.3197f, 15.3984f, 4.2738f, -5.1274f, -3.1148f, 5.0762f, -9.5639f, 1.5951f, 71.0842f,  // 14
        11.2406f, -0.0188f, 13.2922f, -5.6362f, 15.2597f, 4.9486f, -5.5256f, -3.9349f, 4.7049f, -9.1678f, 1.3777f, 67.2419f,  // 15
        10.8436f, 0.0255f, 14.4082f, -7.1459f, 15.2400f, 5.4744f, -5.7459f, -4.5705f, 4.2853f, -8.6595f, 0.9687f, 63.4786f,  // 16
        10.2455f, 0.1017f, 15.5196f, -8.8065f, 14.9044f, 5.8487f, -5.7345f, -5.4368f, 3.8105f, -8.0519f, 0.8875f, 59.7990f,  // 17
        9.6763f, 0.0036f, 16.5968f, -10.4593f, 14.0887f, 5.9912f, -5.7377f, -6.4140f, 3.2868f, -7.6187f, 0.5521f, 56.4969f,  // 18
        8.8845f, 0.1394f, 17.7532f, -12.6862f, 13.2818f, 6.3613f, -5.6228f, -7.1690f, 2.7486f, -7.2653f, 0.4403f, 53.3601f,  // 19
        8.0927f, 0.2753f, 18.9097f, -14.9130f, 12.4748f, 6.7315f, -5.5078f, -7.9241f, 2.2104f, -6.9119f, 0.3285f, 50.2234f,  // 20
        7.3009f, 0.4111f, 20.0662f, -17.1399f, 11.6679f, 7.1017f, -5.3928f, -8.6792f, 1.6722f, -6.5585f, 0.2167f, 47.0867f,  // 21
        6.5091f, 0.5469f, 21.2226f, -19.3667f, 10.8610f, 7.4719f, -5.2779f, -9.4342f, 1.1339f, -6.2051f, 0.1049f, 43.9500f,  // 22
        )

        /** The other card's (the BIOS's right one), as the camera closes in on the chosen. */
        private val OTHER = floatArrayOf(
        8.0025f, 0.2463f, -0.0748f, -0.0933f, 5.7783f, -5.7158f, 0.0285f, 2.3889f, 2.8229f, 24.1309f, 5.0615f, 159.9110f,  // 0
        8.0167f, -0.6302f, 0.0217f, 0.0399f, 5.9432f, -5.6839f, -0.0062f, 2.3013f, 2.8139f, 25.3415f, 5.1175f, 151.0157f,  // 1
        8.0034f, -0.6795f, 0.0130f, 0.0200f, 5.8905f, -5.6998f, 0.0026f, 2.3350f, 2.8190f, 26.7249f, 4.5448f, 142.6199f,  // 2
        8.0004f, 0.0063f, -0.0002f, -0.0007f, 5.6232f, -5.6868f, -0.0002f, 2.8608f, 2.8133f, 28.1527f, 4.5315f, 134.7878f,  // 3
        8.0076f, 0.5237f, -0.0096f, -0.0015f, 5.9705f, -5.6969f, -0.0160f, 2.2750f, 2.8218f, 29.4813f, 4.0804f, 127.1966f,  // 4
        8.0083f, 0.7207f, -0.0143f, -0.0131f, 5.8270f, -5.6925f, -0.0134f, 2.4186f, 2.8175f, 30.6833f, 4.0752f, 120.1475f,  // 5
        8.0067f, 0.5242f, -0.0096f, -0.0013f, 5.9872f, -5.7022f, -0.0153f, 2.2863f, 2.8217f, 31.7511f, 3.6394f, 113.4465f,  // 6
        8.0043f, 0.3885f, -0.0069f, -0.0027f, 6.0862f, -5.6980f, -0.0088f, 2.1774f, 2.8246f, 32.7684f, 3.6849f, 107.1195f,  // 7
        8.0051f, 0.3874f, -0.0063f, -0.0038f, 6.0849f, -5.7008f, -0.0092f, 2.1800f, 2.8184f, 33.7563f, 3.2799f, 101.1617f,  // 8
        8.0029f, 0.4144f, -0.0070f, -0.0005f, 5.9950f, -5.6937f, -0.0138f, 2.2428f, 2.8204f, 34.6908f, 3.2835f, 95.5517f,  // 9
        8.0033f, 0.3904f, -0.0041f, -0.0033f, 6.0813f, -5.7006f, -0.0093f, 2.1859f, 2.8265f, 35.5588f, 2.9291f, 90.2142f,  // 10
        8.0011f, 0.4371f, -0.0060f, -0.0009f, 6.0184f, -5.6920f, -0.0146f, 2.3081f, 2.8236f, 36.3987f, 2.9385f, 85.2270f,  // 11
        7.9987f, -0.0220f, -0.0013f, 0.0010f, 5.7322f, -5.6921f, -0.0028f, 2.5976f, 2.8136f, 37.0896f, 2.5646f, 80.5245f,  // 12
        8.0024f, 0.0092f, 0.0010f, 0.0005f, 5.6248f, -5.6851f, 0.0041f, 2.8748f, 2.8174f, 37.8401f, 2.5624f, 76.1117f,  // 13
        7.9963f, 0.0094f, -0.0006f, -0.0019f, 5.9837f, -5.6991f, -0.0065f, 2.2589f, 2.8238f, 38.5339f, 2.3284f, 71.7650f,  // 14
        7.9964f, -0.0090f, -0.0010f, -0.0027f, 5.6139f, -5.6855f, -0.0044f, 2.8192f, 2.8095f, 39.1879f, 2.2790f, 67.8700f,  // 15
        8.0003f, 0.0087f, -0.0003f, 0.0016f, 5.6150f, -5.6921f, 0.0008f, 2.8613f, 2.8130f, 39.8184f, 2.0240f, 64.1143f,  // 16
        7.9975f, -0.0093f, -0.0011f, -0.0016f, 5.6203f, -5.6862f, -0.0034f, 2.8204f, 2.8108f, 40.3999f, 2.0329f, 60.5410f,  // 17
        7.9978f, -0.0119f, -0.0008f, -0.0021f, 5.9454f, -5.7051f, -0.0051f, 2.2865f, 2.8325f, 40.9575f, 1.8548f, 57.0941f,  // 18
        7.9989f, -0.0031f, -0.0015f, 0.0016f, 5.6335f, -5.6868f, -0.0020f, 2.8414f, 2.8113f, 41.4827f, 1.8179f, 54.0058f,  // 19
        7.9988f, 0.0093f, -0.0009f, -0.0001f, 5.6098f, -5.6922f, -0.0019f, 2.8554f, 2.8128f, 41.9797f, 1.6077f, 51.0077f,  // 20
        8.0030f, 0.0052f, -0.0001f, 0.0008f, 5.6273f, -5.6848f, 0.0030f, 2.8515f, 2.8129f, 42.4534f, 1.6202f, 48.1801f,  // 21
        8.0030f, 0.0052f, -0.0001f, 0.0008f, 5.6273f, -5.6848f, 0.0030f, 2.8515f, 2.8129f, 42.9270f, 1.6326f, 45.3524f,  // 22
        )
    }
}
