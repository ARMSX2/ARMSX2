package com.armsx2.ui.ps2

import android.opengl.GLES30
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import kotlin.math.max
import kotlin.math.sqrt

/**
 * Drawing in the PS2 menu's own terms: a 640x448 frame (the console's, at frame height), colours on
 * the GS scale where 128 is full, and the GS blend modes the menu uses. Everything is batched as
 * triangles {x, y, u, v, r, g, b, a}; [flush] draws the batch with one texture and one blend.
 *
 * The frame can be wider than the console's ([frameW]): the 640 pixels the BIOS composes stay in
 * the middle and the scene goes on to the screen's edges, as the console's camera would see it with
 * a wider picture. Render targets can be [scale] times the console's resolution; lines keep the
 * console's width, a pixel across, as an upscaling emulator draws them.
 */
internal class Ps2Gl {
    /** The frame's width in frame pixels: 640 for 4:3, wider for a wider screen. */
    var frameW = 640f
        private set

    /** Where the frame starts, in frame pixels (negative when it is wider than the console's). */
    val left: Float get() = (640f - frameW) / 2f

    /**
     * The frame's height in frame rows: the console's 448, or more on a screen taller than 4:3 when
     * PS2 Mode fills it ([Ps2Aspect.FULL]): the 448 rows the BIOS composes stay in the middle and the
     * scene goes on above and below them, as [frameW] widens it to the sides.
     */
    var frameH = 448f
        private set

    /** Where the frame starts, in frame rows (negative when it is taller than the console's). */
    val top: Float get() = (448f - frameH) / 2f

    /** The render targets' rows to the frame's: a field, half of them, as the console draws. */
    val fieldH: Float get() = frameH / 2f

    /** Render targets' pixels to a console pixel. */
    var scale = 1f
        private set

    /** Sets the frame for a [w] x [h] screen and the targets' [scale]; [tall] lets it reach above and below. */
    fun setFrame(w: Int, h: Int, scale: Float, tall: Boolean = false) {
        frameW = frameWidth(w, h)
        frameH = if (tall) frameHeight(w, h) else 448f
        this.scale = scale
    }

    /** A target's u for frame x, across the whole frame. */
    fun su(x: Float) = (x - left) / frameW

    /** A target's v for frame y (render targets are bottom-up in GL). */
    fun sv(y: Float) = 1f - (y - top) / frameH

    /**
     * [MASK] writes only the destination's alpha, from the texture's (an alpha mask laid on a face);
     * [ADD_DEST] adds colour x the destination's alpha on the console's scale (128 = 1.0, so twice
     * what GL reads), as the GS's (Cs - 0) x Ad + Cd does over such a mask.
     *
     * [ADD_GS] adds a texture ([Ps2Bios.textureGsAlpha]) as the GS adds it: colour x the texel's
     * alpha x the vertex's (128 = 1.0), the texel's read at half what is stored, as the GS sees it,
     * each product cut down to a whole step as the console cuts them (and PCSX2's shaders after it),
     * so a glow's faint edge, under a step, adds nothing.
     */
    enum class Blend { OPAQUE, ALPHA, ADD_FIXED, ADD_GS, MASK, ADD_DEST, ADD_COVER }

    private var texProg = 0
    private var colProg = 0
    private var vao = 0
    private var vbo = 0
    private val floats = FloatArray(8 * 6 * 4096)
    private var count = 0
    private val buf: FloatBuffer = ByteBuffer.allocateDirect(floats.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer()

    /** Uniform locations, looked up once: per program, uTex, uGs, uMvp0, uMvp1. */
    private val texLoc = IntArray(4)
    private val colLoc = IntArray(4)

    fun init() {
        texProg = program(VS, FS_TEX)
        colProg = program(VS, FS_COL)
        for ((prog, loc) in listOf(texProg to texLoc, colProg to colLoc)) {
            loc[0] = GLES30.glGetUniformLocation(prog, "uTex")
            loc[1] = GLES30.glGetUniformLocation(prog, "uGs")
            loc[2] = GLES30.glGetUniformLocation(prog, "uMvp0")
            loc[3] = GLES30.glGetUniformLocation(prog, "uMvp1")
        }
        val ids = IntArray(1)
        GLES30.glGenVertexArrays(1, ids, 0); vao = ids[0]
        GLES30.glGenBuffers(1, ids, 0); vbo = ids[0]
        GLES30.glBindVertexArray(vao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, vbo)
        GLES30.glBufferData(GLES30.GL_ARRAY_BUFFER, floats.size * 4, null, GLES30.GL_STREAM_DRAW)
        GLES30.glEnableVertexAttribArray(0)
        GLES30.glVertexAttribPointer(0, 2, GLES30.GL_FLOAT, false, 32, 0)
        GLES30.glEnableVertexAttribArray(1)
        GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, 32, 8)
        GLES30.glEnableVertexAttribArray(2)
        GLES30.glVertexAttribPointer(2, 4, GLES30.GL_FLOAT, false, 32, 16)
        GLES30.glBindVertexArray(0)
    }

    /** Uploads an RGBA image; [repeat] tiles it (the fog), else edges clamp. */
    fun texture(t: Ps2Texture, linear: Boolean = true, repeat: Boolean = false, mipmap: Boolean = false): Int {
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, ids[0])
        val bb = ByteBuffer.allocateDirect(t.rgba.size).order(ByteOrder.nativeOrder())
        bb.put(t.rgba).position(0)
        GLES30.glPixelStorei(GLES30.GL_UNPACK_ALIGNMENT, 1)
        // Fixed storage, then the image into it ([mipmap]: its smaller levels too, for a texture
        // the console samples trilinear as it recedes).
        val levels = if (mipmap) 1 + (31 - Integer.numberOfLeadingZeros(maxOf(t.width, t.height))) else 1
        GLES30.glTexStorage2D(GLES30.GL_TEXTURE_2D, levels, GLES30.GL_RGBA8, t.width, t.height)
        GLES30.glTexSubImage2D(GLES30.GL_TEXTURE_2D, 0, 0, 0, t.width, t.height, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, bb)
        if (mipmap) GLES30.glGenerateMipmap(GLES30.GL_TEXTURE_2D)
        val f = if (linear) GLES30.GL_LINEAR else GLES30.GL_NEAREST
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, if (mipmap) GLES30.GL_LINEAR_MIPMAP_LINEAR else f)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, f)
        val w = if (repeat) GLES30.GL_REPEAT else GLES30.GL_CLAMP_TO_EDGE
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, w)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, w)
        return ids[0]
    }

    /** One vertex; colour on the GS scale (128 = full). */
    fun v(x: Float, y: Float, u: Float, vv: Float, r: Float, g: Float, b: Float, a: Float) {
        if (count + 8 > floats.size) return
        floats[count++] = x; floats[count++] = y; floats[count++] = u; floats[count++] = vv
        floats[count++] = r / 128f; floats[count++] = g / 128f; floats[count++] = b / 128f; floats[count++] = a / 128f
    }

    /** An axis-aligned sprite; uv in 0..1. */
    fun sprite(x0: Float, y0: Float, x1: Float, y1: Float, u0: Float, v0: Float, u1: Float, v1: Float,
               r: Float, g: Float, b: Float, a: Float) {
        v(x0, y0, u0, v0, r, g, b, a); v(x1, y0, u1, v0, r, g, b, a); v(x0, y1, u0, v1, r, g, b, a)
        v(x1, y0, u1, v0, r, g, b, a); v(x0, y1, u0, v1, r, g, b, a); v(x1, y1, u1, v1, r, g, b, a)
    }

    /**
     * A line as the GS draws one into a field, as a quad: a pixel across and a field row (two frame
     * rows) deep, at any [scale], where GL's own lines are a single target pixel. Colours per end.
     */
    fun line(x0: Float, y0: Float, x1: Float, y1: Float, r0: Float, g0: Float, b0: Float, a0: Float,
             r1: Float, g1: Float, b1: Float, a1: Float) {
        val dx = x1 - x0; val dy = y1 - y0
        val len = sqrt(dx * dx + dy * dy)
        if (len < 1e-3f) return
        val ox = -dy / len * 0.5f; val oy = dx / len
        v(x0 + ox, y0 + oy, 0f, 0f, r0, g0, b0, a0); v(x1 + ox, y1 + oy, 0f, 0f, r1, g1, b1, a1); v(x0 - ox, y0 - oy, 0f, 0f, r0, g0, b0, a0)
        v(x1 + ox, y1 + oy, 0f, 0f, r1, g1, b1, a1); v(x0 - ox, y0 - oy, 0f, 0f, r0, g0, b0, a0); v(x1 - ox, y1 - oy, 0f, 0f, r1, g1, b1, a1)
    }

    /** Draws the batch: with [tex] (0 = flat colour), [blend], and for the fixed blends the GS FIX (0..128). */
    fun flush(tex: Int, blend: Blend, fix: Int = 128) {
        if (count == 0) return
        when (blend) {
            Blend.OPAQUE -> GLES30.glDisable(GLES30.GL_BLEND)
            Blend.ALPHA -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_SRC_ALPHA, GLES30.GL_ONE_MINUS_SRC_ALPHA) }
            Blend.ADD_FIXED -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendColor(0f, 0f, 0f, fix / 128f)
                GLES30.glBlendFunc(GLES30.GL_CONSTANT_ALPHA, GLES30.GL_ONE)
            }
            Blend.ADD_GS -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_ONE, GLES30.GL_ONE) }
            Blend.MASK -> { GLES30.glDisable(GLES30.GL_BLEND); GLES30.glColorMask(false, false, false, true) }
            Blend.ADD_DEST -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_DST_ALPHA, GLES30.GL_ONE) }
            // An antialiased line as the GS blends it (AA1): its colour added whole, its alpha kept.
            Blend.ADD_COVER -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFuncSeparate(GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ZERO) }
        }
        val prog = if (tex != 0) texProg else colProg
        val loc = if (tex != 0) texLoc else colLoc
        GLES30.glUseProgram(prog)
        if (tex != 0) GLES30.glUniform1i(loc[1], when (blend) { Blend.ADD_GS -> 1; Blend.ADD_DEST -> 2; else -> 0 })
        // Frame x from [left] to [left] + [frameW] and y from [top] to [top] + [frameH] fill the target.
        GLES30.glUniform4f(loc[2], 2f / frameW, 0f, 0f, -640f / frameW)
        GLES30.glUniform4f(loc[3], 0f, -2f / frameH, 0f, 1f + 2f * top / frameH)
        if (tex != 0) {
            GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glUniform1i(loc[0], 0)
        }
        buf.clear(); buf.put(floats, 0, count); buf.position(0)
        GLES30.glBindVertexArray(vao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, vbo)
        // Fresh storage for every draw: writing into storage a draw still queued would make the
        // driver copy it or wait for the GPU, a few hundred times a frame in System Configuration.
        GLES30.glBufferData(GLES30.GL_ARRAY_BUFFER, count * 4, buf, GLES30.GL_STREAM_DRAW)
        GLES30.glDrawArrays(GLES30.GL_TRIANGLES, 0, count / 8)
        GLES30.glBindVertexArray(0)
        if (blend == Blend.MASK) GLES30.glColorMask(true, true, true, true)
        count = 0
    }

    /**
     * An offscreen colour target of [width] x [height] pixels covering the whole frame, sampled
     * linearly. [depth], a depth renderbuffer of the same size, is shared by every target given it,
     * as the GS has one Z buffer whichever frame buffer it draws into.
     */
    class Target(val width: Int, val height: Int, depth: Int = 0) {
        val tex: Int
        val fbo: Int
        init {
            val ids = IntArray(1)
            GLES30.glGenTextures(1, ids, 0); tex = ids[0]
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glTexStorage2D(GLES30.GL_TEXTURE_2D, 1, GLES30.GL_RGBA8, width, height)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
            GLES30.glGenFramebuffers(1, ids, 0); fbo = ids[0]
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, fbo)
            GLES30.glFramebufferTexture2D(GLES30.GL_FRAMEBUFFER, GLES30.GL_COLOR_ATTACHMENT0, GLES30.GL_TEXTURE_2D, tex, 0)
            if (depth != 0) GLES30.glFramebufferRenderbuffer(GLES30.GL_FRAMEBUFFER, GLES30.GL_DEPTH_ATTACHMENT, GLES30.GL_RENDERBUFFER, depth)
            GLES30.glClearColor(0f, 0f, 0f, 1f)
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        }
        fun bind() {
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, fbo)
            GLES30.glViewport(0, 0, width, height)
            // The screen is drawn colour only; a target takes the GS's alpha as well.
            GLES30.glColorMask(true, true, true, true)
        }

        fun release() {
            GLES30.glDeleteFramebuffers(1, intArrayOf(fbo), 0)
            GLES30.glDeleteTextures(1, intArrayOf(tex), 0)
        }
    }

    // ---- The GS path: what the console's draws need that the simple batch above does not. ----

    /**
     * The GS blend equations the menu uses, Cv = (A - B) * C + D on 0..255 colours with 128 = 1.0:
     * OFF writes the source; BLEND is (Cs - Cd) As + Cd; ADD is Cs As + Cd; SUB is Cd - Cs As; ADD_FIX is
     * Cs FIX + Cd; DIM is BLEND with a black source, Cd (1 - As), cut down to a whole step as the GS
     * cuts it. The destination alpha always becomes the source alpha, as the GS writes it.
     */
    enum class Gs { OFF, BLEND, ADD, SUB, ADD_FIX, LERP_FIX, ADD_COVER, DIM }

    /** The GS depth test: none, ALWAYS (draws and writes Z), or GREATER (draws where Z is above the buffer's). */
    enum class Zt { NONE, ALWAYS, GREATER }

    private var gsProg = 0
    private val gsLoc = IntArray(7)
    private val gsFloats = FloatArray(10 * 3 * 8192)
    private var gsCount = 0
    private var gsVao = 0
    private var gsVbo = 0
    private val gsBuf: FloatBuffer = ByteBuffer.allocateDirect(gsFloats.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer()

    fun releaseDepth(id: Int) = GLES30.glDeleteRenderbuffers(1, intArrayOf(id), 0)

    /** A depth renderbuffer for [Target]s that share one Z buffer. */
    fun depthBuffer(width: Int, height: Int): Int {
        val ids = IntArray(1)
        GLES30.glGenRenderbuffers(1, ids, 0)
        GLES30.glBindRenderbuffer(GLES30.GL_RENDERBUFFER, ids[0])
        GLES30.glRenderbufferStorage(GLES30.GL_RENDERBUFFER, GLES30.GL_DEPTH_COMPONENT24, width, height)
        return ids[0]
    }

    /**
     * One GS vertex: frame position, [z] the depth (0..1, larger nearer the GS's far end of its Z
     * range as the console counts it), [w] the eye depth for perspective-correct texturing (1 for
     * flat sprites), uv normalised, colour on the GS scale (128 = full for textures).
     */
    fun g(x: Float, y: Float, z: Float, w: Float, u: Float, v: Float, r: Float, gg: Float, b: Float, a: Float) {
        if (gsCount + 10 > gsFloats.size) return
        val f = gsFloats
        f[gsCount++] = x * w; f[gsCount++] = y * w; f[gsCount++] = z; f[gsCount++] = w
        f[gsCount++] = u; f[gsCount++] = v
        f[gsCount++] = r / 128f; f[gsCount++] = gg / 128f; f[gsCount++] = b / 128f; f[gsCount++] = a / 128f
    }

    /**
     * Draws the GS batch with [tex] (0 = untextured), [mode], [fix] for ADD_FIX; [ct24] samples [tex]
     * as the GS reads a 24-bit frame (alpha 127 where the colour is not black, else 0, by TEXA);
     * [zt] the depth test; [whole] cuts the texel and MODULATE down to whole steps as the GS does.
     */
    fun gflush(tex: Int, mode: Gs, fix: Int = 128, ct24: Boolean = false, zt: Zt = Zt.NONE, whole: Boolean = false) {
        if (gsCount == 0) return
        if (gsProg == 0) {
            gsProg = program(GS_VS, GS_FS)
            gsLoc[0] = GLES30.glGetUniformLocation(gsProg, "uTex")
            gsLoc[1] = GLES30.glGetUniformLocation(gsProg, "uMode")
            gsLoc[2] = GLES30.glGetUniformLocation(gsProg, "uPremul")
            gsLoc[3] = GLES30.glGetUniformLocation(gsProg, "uX")
            gsLoc[4] = GLES30.glGetUniformLocation(gsProg, "uWhole")
            gsLoc[5] = GLES30.glGetUniformLocation(gsProg, "uY")
            gsLoc[6] = GLES30.glGetUniformLocation(gsProg, "uDepth")
            val ids = IntArray(1)
            GLES30.glGenVertexArrays(1, ids, 0); gsVao = ids[0]
            GLES30.glGenBuffers(1, ids, 0); gsVbo = ids[0]
            GLES30.glBindVertexArray(gsVao)
            GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, gsVbo)
            GLES30.glBufferData(GLES30.GL_ARRAY_BUFFER, gsFloats.size * 4, null, GLES30.GL_STREAM_DRAW)
            GLES30.glEnableVertexAttribArray(0)
            GLES30.glVertexAttribPointer(0, 4, GLES30.GL_FLOAT, false, 40, 0)
            GLES30.glEnableVertexAttribArray(1)
            GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, 40, 16)
            GLES30.glEnableVertexAttribArray(2)
            GLES30.glVertexAttribPointer(2, 4, GLES30.GL_FLOAT, false, 40, 24)
            GLES30.glBindVertexArray(0)
        }
        var premul = 0
        GLES30.glBlendEquationSeparate(GLES30.GL_FUNC_ADD, GLES30.GL_FUNC_ADD)
        when (mode) {
            Gs.OFF -> GLES30.glDisable(GLES30.GL_BLEND)
            Gs.BLEND -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendFuncSeparate(GLES30.GL_SRC_ALPHA, GLES30.GL_ONE_MINUS_SRC_ALPHA, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            // Cd (1 - As) less just under half a step, which GL's rounding then takes down to the
            // step below, as the GS's own arithmetic does (PCSX2 offsets its blends by 124/256 so).
            Gs.DIM -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendEquationSeparate(GLES30.GL_FUNC_REVERSE_SUBTRACT, GLES30.GL_FUNC_ADD)
                GLES30.glBlendFuncSeparate(GLES30.GL_ONE, GLES30.GL_ONE_MINUS_SRC_ALPHA, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            Gs.ADD -> {
                premul = 1
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendFuncSeparate(GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            Gs.SUB -> {
                premul = 1
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendEquationSeparate(GLES30.GL_FUNC_REVERSE_SUBTRACT, GLES30.GL_FUNC_ADD)
                GLES30.glBlendFuncSeparate(GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            Gs.ADD_FIX -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendColor(0f, 0f, 0f, fix / 128f)
                GLES30.glBlendFuncSeparate(GLES30.GL_CONSTANT_ALPHA, GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            // Cs + Cd, the destination alpha the source's: an antialiased line (AA1) as the GS blends
            // it, by its coverage (whole inside the line) in place of its alpha.
            Gs.ADD_COVER -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendFuncSeparate(GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
            // (Cs - Cd) FIX + Cd: the frame moved toward the source by FIX.
            Gs.LERP_FIX -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendColor(0f, 0f, 0f, fix / 128f)
                GLES30.glBlendFuncSeparate(GLES30.GL_CONSTANT_ALPHA, GLES30.GL_ONE_MINUS_CONSTANT_ALPHA, GLES30.GL_ONE, GLES30.GL_ZERO)
            }
        }
        when (zt) {
            Zt.NONE -> GLES30.glDisable(GLES30.GL_DEPTH_TEST)
            Zt.ALWAYS -> { GLES30.glEnable(GLES30.GL_DEPTH_TEST); GLES30.glDepthFunc(GLES30.GL_ALWAYS); GLES30.glDepthMask(true) }
            Zt.GREATER -> { GLES30.glEnable(GLES30.GL_DEPTH_TEST); GLES30.glDepthFunc(GLES30.GL_GREATER); GLES30.glDepthMask(true) }
        }
        GLES30.glUseProgram(gsProg)
        GLES30.glUniform1i(gsLoc[1], if (tex == 0) 0 else if (ct24) 2 else 1)
        GLES30.glUniform1i(gsLoc[2], premul)
        GLES30.glUniform1i(gsLoc[4], if (mode == Gs.DIM) 2 else if (whole) 1 else 0)
        GLES30.glUniform2f(gsLoc[3], 2f / frameW, 640f / frameW)
        GLES30.glUniform2f(gsLoc[5], 2f / frameH, 1f + 2f * top / frameH)
        // With no depth test the depth is never read or written, so it stays off the clip planes (GS_VS).
        GLES30.glUniform1f(gsLoc[6], if (zt == Zt.NONE) 0f else 1f)
        if (tex != 0) {
            GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glUniform1i(gsLoc[0], 0)
        }
        gsBuf.clear(); gsBuf.put(gsFloats, 0, gsCount); gsBuf.position(0)
        GLES30.glBindVertexArray(gsVao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, gsVbo)
        GLES30.glBufferData(GLES30.GL_ARRAY_BUFFER, gsCount * 4, gsBuf, GLES30.GL_STREAM_DRAW)
        GLES30.glDrawArrays(GLES30.GL_TRIANGLES, 0, gsCount / 10)
        GLES30.glBindVertexArray(0)
        GLES30.glDisable(GLES30.GL_DEPTH_TEST)
        GLES30.glBlendEquationSeparate(GLES30.GL_FUNC_ADD, GLES30.GL_FUNC_ADD)
        gsCount = 0
    }

    /**
     * A GS line as [line] draws it (a frame pixel across, a field row deep, at any scale), with a
     * depth at each end for the GS's Z test; one colour, as a flat-shaded line takes its last vertex's.
     */
    fun gline(x0: Float, y0: Float, z0: Float, x1: Float, y1: Float, z1: Float, r: Float, gg: Float, b: Float, a: Float) {
        val dx = x1 - x0; val dy = y1 - y0
        val len = sqrt(dx * dx + dy * dy)
        if (len < 1e-3f) return
        val ox = -dy / len * 0.5f; val oy = dx / len
        g(x0 + ox, y0 + oy, z0, 1f, 0f, 0f, r, gg, b, a); g(x1 + ox, y1 + oy, z1, 1f, 0f, 0f, r, gg, b, a); g(x0 - ox, y0 - oy, z0, 1f, 0f, 0f, r, gg, b, a)
        g(x1 + ox, y1 + oy, z1, 1f, 0f, 0f, r, gg, b, a); g(x0 - ox, y0 - oy, z0, 1f, 0f, 0f, r, gg, b, a); g(x1 - ox, y1 - oy, z1, 1f, 0f, 0f, r, gg, b, a)
    }

    /** A GS sprite in frame pixels, uv normalised, flat (w = 1). */
    fun gsprite(x0: Float, y0: Float, x1: Float, y1: Float, u0: Float, v0: Float, u1: Float, v1: Float,
                r: Float, gg: Float, b: Float, a: Float, z: Float = 0f) {
        g(x0, y0, z, 1f, u0, v0, r, gg, b, a); g(x1, y0, z, 1f, u1, v0, r, gg, b, a); g(x0, y1, z, 1f, u0, v1, r, gg, b, a)
        g(x1, y0, z, 1f, u1, v0, r, gg, b, a); g(x0, y1, z, 1f, u0, v1, r, gg, b, a); g(x1, y1, z, 1f, u1, v1, r, gg, b, a)
    }

    /** A GS sprite over the whole frame, reading the whole of a full-frame target (uv bottom-up). */
    fun gfull(r: Float = 128f, gg: Float = 128f, b: Float = 128f, a: Float = 128f) =
        gsprite(left, top, left + frameW, top + frameH, 0f, 1f, 1f, 0f, r, gg, b, a)

    /** An untextured sprite over the whole frame. */
    fun fill(r: Float, g: Float, b: Float, a: Float) = sprite(left, top, left + frameW, top + frameH, 0f, 0f, 1f, 1f, r, g, b, a)

    /** Draws [src] over the whole current target. Render-target textures are bottom-up in GL. */
    fun blit(src: Target, blend: Blend, fix: Int = 128, r: Float = 128f, g: Float = 128f, b: Float = 128f, a: Float = 128f) {
        sprite(left, top, left + frameW, top + frameH, 0f, 1f, 1f, 0f, r, g, b, a)
        flush(src.tex, blend, fix)
    }

    private fun program(vs: String, fs: String): Int {
        fun shader(type: Int, src: String): Int {
            val s = GLES30.glCreateShader(type)
            GLES30.glShaderSource(s, src)
            GLES30.glCompileShader(s)
            val ok = IntArray(1)
            GLES30.glGetShaderiv(s, GLES30.GL_COMPILE_STATUS, ok, 0)
            check(ok[0] != 0) { "shader: " + GLES30.glGetShaderInfoLog(s) }
            return s
        }
        val p = GLES30.glCreateProgram()
        GLES30.glAttachShader(p, shader(GLES30.GL_VERTEX_SHADER, vs))
        GLES30.glAttachShader(p, shader(GLES30.GL_FRAGMENT_SHADER, fs))
        GLES30.glBindAttribLocation(p, 0, "aPos")
        GLES30.glBindAttribLocation(p, 1, "aUv")
        GLES30.glBindAttribLocation(p, 2, "aCol")
        GLES30.glLinkProgram(p)
        val ok = IntArray(1)
        GLES30.glGetProgramiv(p, GLES30.GL_LINK_STATUS, ok, 0)
        check(ok[0] != 0) { "link: " + GLES30.glGetProgramInfoLog(p) }
        return p
    }

    companion object {
        /** The frame's width for a [w] x [h] screen: a frame row is 480 / 448 as tall as a frame pixel is wide, as the console's 448 rows fill a 4:3 picture. */
        fun frameWidth(w: Int, h: Int): Float = if (h > 0) max(640f, 480f * w / h) else 640f

        /** The frame's height for a [w] x [h] screen when it fills one taller than 4:3: whole rows, kept even, so a field is whole too. */
        fun frameHeight(w: Int, h: Int): Float = if (w > 0) max(448f, 2f * kotlin.math.round(448f * 4f * h / (3f * w) / 2f)) else 448f

        private const val VS = """#version 300 es
            layout(location = 0) in vec2 aPos;
            layout(location = 1) in vec2 aUv;
            layout(location = 2) in vec4 aCol;
            uniform vec4 uMvp0;
            uniform vec4 uMvp1;
            out vec2 vUv;
            out vec4 vCol;
            void main() {
                gl_Position = vec4(aPos.x * uMvp0.x + uMvp0.w, aPos.y * uMvp1.y + uMvp1.w, 0.0, 1.0);
                vUv = aUv;
                vCol = aCol;
            }"""
        // GS MODULATE: texel x vertex colour, 128 = 1.0, so a colour above 128 brightens. With uGs 1
        // the colour leaves premultiplied by the texel's alpha times the vertex's, for an additive
        // blend: the orbs' glow and heart, whose alpha the GS sees at half what the BIOS stores (their
        // 254 is its 127, about 1.0); read at the stored value, every glow was twice as strong as the
        // BIOS's. It is worked in the GS's whole numbers (0-255, 128 = 1.0): the filtered texel, the
        // texel x the vertex colour and that x the alpha each cut down to a step, as PCSX2's own
        // shaders cut them (trunc(t * 255 + 0.05), trunc(C * T / 128)), so a glow fades out where the
        // console's does; kept fractional, the edge of every glow stayed on as a pale haze.
        // Its coordinates are highp: the whole frame is drawn to the screen through this (up to some
        // 1900 pixels across), and a GPU that keeps mediump at 16 bits (Mali, PowerVR) placed each
        // texel up to a pixel off, the picture shimmering; Adreno happened to keep them at 32.
        private const val FS_TEX = """#version 300 es
            precision mediump float;
            uniform highp sampler2D uTex;
            uniform int uGs;
            in highp vec2 vUv;
            in vec4 vCol;
            out vec4 o;
            void main() {
                highp vec4 t = texture(uTex, vUv);
                if (uGs == 1) {
                    highp vec3 ct = floor(t.rgb * 255.0 + 0.05);
                    highp float at = floor(t.a * 127.5 + 0.05);
                    highp vec4 cv = floor(vCol * 128.0 + 0.5);
                    highp vec3 cs = min(floor(ct * cv.rgb / 128.0), vec3(255.0));
                    highp float sa = floor(at * cv.a / 128.0);
                    o = vec4(floor(cs * sa / 128.0) / 255.0, 1.0);
                } else if (uGs == 2) {
                    o = vec4(clamp(t.rgb * vCol.rgb * (255.0 / 128.0), 0.0, 1.0), 1.0);
                } else {
                    o = clamp(t * vCol, 0.0, 1.0);
                }
            }"""
        // Untextured, the GS writes the vertex colour as it is: 255 is full there, so 128 on this
        // scale is half. Alpha keeps the blend scale, 128 = 1.0.
        private const val FS_COL = """#version 300 es
            precision mediump float;
            in vec2 vUv;
            in vec4 vCol;
            out vec4 o;
            void main() { o = vec4(clamp(vCol.rgb * 0.5, 0.0, 1.0), clamp(vCol.a, 0.0, 1.0)); }"""
        // Positions arrive multiplied by w, so uv interpolates perspective-correct as the GS's STQ does.
        // Only a draw that tests depth (uDepth 1) takes the GS's z; the rest sit mid-range. At z 0 a
        // vertex lies exactly on the near clip plane, and where w is not 1 a GPU whose divide by w is
        // not exact (Mali) can put it a hair behind: every triangle it is in is then clipped whole
        // (its other corners lie on the plane too), a black hole in the tunnel's walls.
        private const val GS_VS = """#version 300 es
            layout(location = 0) in vec4 aPos;
            layout(location = 1) in vec2 aUv;
            layout(location = 2) in vec4 aCol;
            uniform vec2 uX;
            uniform vec2 uY;
            uniform float uDepth;
            out vec2 vUv;
            out vec4 vCol;
            void main() {
                float w = aPos.w;
                gl_Position = vec4(aPos.x * uX.x - w * uX.y, w * uY.y - aPos.y * uY.x, (aPos.z * 2.0 - 1.0) * uDepth * w, w);
                vUv = aUv;
                vCol = aCol;
            }"""
        // uMode 0: the vertex colour as the GS writes it untextured (255 full); 1: MODULATE with the
        // texture's own alpha; 2: MODULATE reading a 24-bit frame, alpha 127 unless the texel is black.
        // uPremul folds the source alpha into the colour for the GS's additive and subtractive blends,
        // whose alpha can exceed 1. uWhole 1 cuts the texel and MODULATE down to whole steps as the GS
        // does (and PCSX2's shaders: trunc(t * 255 + 0.05), trunc(C * T / 128)); 2 is DIM's source,
        // the 124/256 of a step its blend takes away.
        private const val GS_FS = """#version 300 es
            precision highp float;
            uniform highp sampler2D uTex;
            uniform int uMode;
            uniform int uPremul;
            uniform int uWhole;
            in vec2 vUv;
            in vec4 vCol;
            out vec4 o;
            void main() {
                vec4 c;
                if (uMode == 0) {
                    c = vec4(vCol.rgb * 0.5, vCol.a);
                } else {
                    vec4 t = texture(uTex, vUv);
                    if (uMode == 2) t.a = (t.r + t.g + t.b > 0.0) ? 127.0 / 128.0 : 0.0;
                    c = t * vCol;
                    if (uWhole == 1) c.rgb = floor(floor(t.rgb * 255.0 + 0.05) * floor(vCol.rgb * 128.0 + 0.5) / 128.0) / 255.0;
                }
                if (uWhole == 2) c.rgb = vec3(124.0 / 65280.0);
                c.rgb = clamp(c.rgb, 0.0, 1.0);
                if (uPremul == 1) c.rgb *= c.a;
                o = vec4(clamp(c.rgb, 0.0, 1.0), clamp(c.a, 0.0, 1.0));
            }"""
    }
}

/**
 * The menu's ASCII font as the console draws it: FNTASCII's 32x40 cells, each glyph cut from half a
 * texel left of its ink to a texel and a half right of it and drawn 1:1, the next starting 3 pixels
 * before the last one ends; a space is 13. Shared by the GL font and the Compose one, so both
 * measure a string alike.
 */
class Ps2Glyphs(sheet: Ps2Texture) {
    internal val u0 = FloatArray(96)
    internal val u1 = FloatArray(96)

    init {
        for (c in 0 until 96) {
            val cx = (c % 8) * 32
            val cy = (c / 8) * 40
            var min = 32; var max = -1
            for (y in 0 until 40) for (x in 0 until 32) {
                val a = sheet.rgba[((cy + y) * sheet.width + cx + x) * 4 + 3].toInt() and 0xFF
                if (a > 0) { if (x < min) min = x; if (x > max) max = x }
            }
            if (max < 0) { u0[c] = cx + 0.5f; u1[c] = cx + 12.5f }
            else { u0[c] = cx + min - 0.5f; u1[c] = cx + max + 1.5f }
        }
    }

    /** The sheet index of [ch], or -1 for a character the sheet does not have. */
    fun index(ch: Char): Int = (ch.code - 0x20).takeIf { it in 0 until 95 } ?: -1

    /** A glyph's drawn width at scale 1, in frame pixels. */
    fun width(i: Int): Float = u1[i] - u0[i] + 1f

    /** Width of [s] at [scale]; characters the sheet lacks count as [other] gives them. */
    fun width(s: String, scale: Float = 1f, other: (Char) -> Float = { 13f }): Float {
        var w = 0f
        for (ch in s) {
            val i = index(ch)
            w += if (i >= 0) (width(i) - 3f) * scale else other(ch) * scale
        }
        return w + 3f * scale
    }
}

/** [Ps2Glyphs] drawn by the GL scene. Characters the sheet lacks show as '?'. */
internal class Ps2Font(sheet: Ps2Texture) {
    private val glyphs = Ps2Glyphs(sheet)
    private val sheetW = sheet.width.toFloat()
    private val sheetH = sheet.height.toFloat()

    private fun index(ch: Char) = glyphs.index(ch).takeIf { it >= 0 } ?: ('?'.code - 0x20)

    fun width(s: String, scale: Float = 1f): Float = glyphs.width(s, scale) { glyphs.width(index('?')) - 3f }

    /** Queues [s] at its top left (x, y), GS colour (r, g, b, a); the caller flushes with the sheet. */
    fun draw(gl: Ps2Gl, s: String, x: Float, y: Float, r: Float, g: Float, b: Float, a: Float, scale: Float = 1f, spacing: Float = 0f) {
        var px = x
        for (ch in s) {
            val i = index(ch)
            val w = glyphs.width(i) * scale
            val cy = (i / 8) * 40f
            gl.sprite(px, y, px + w, y + 40f * scale, glyphs.u0[i] / sheetW, (cy + 0.5f) / sheetH, glyphs.u1[i] / sheetW, (cy + 39.5f) / sheetH, r, g, b, a)
            px += w - 3f * scale + spacing
        }
    }
}
