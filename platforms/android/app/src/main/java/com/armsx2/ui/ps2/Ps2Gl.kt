package com.armsx2.ui.ps2

import android.opengl.GLES30
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import kotlin.math.sqrt

/**
 * Drawing in the PS2 menu's own terms: a 640x448 frame (the console's, at frame height), colours on
 * the GS scale where 128 is full, and the GS blend modes the menu uses. Everything is batched as
 * triangles {x, y, u, v, r, g, b, a}; [flush] draws the batch with one texture and one blend.
 */
internal class Ps2Gl {
    enum class Blend { OPAQUE, ALPHA, ADD, ADD_FIXED, FADE_FIXED }

    private var texProg = 0
    private var colProg = 0
    private var vao = 0
    private var vbo = 0
    private val floats = FloatArray(8 * 6 * 4096)
    private var count = 0
    private val buf: FloatBuffer = ByteBuffer.allocateDirect(floats.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer()

    /** Frame -> clip space for the current target (640x448, origin top left). */
    private val mvp = floatArrayOf(1f / 320f, 0f, 0f, -1f, 0f, -1f / 224f, 0f, 1f)

    fun init() {
        texProg = program(VS, FS_TEX)
        colProg = program(VS, FS_COL)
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
    fun texture(t: Ps2Texture, linear: Boolean = true, repeat: Boolean = false): Int {
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, ids[0])
        val bb = ByteBuffer.allocateDirect(t.rgba.size).order(ByteOrder.nativeOrder())
        bb.put(t.rgba).position(0)
        GLES30.glTexImage2D(GLES30.GL_TEXTURE_2D, 0, GLES30.GL_RGBA, t.width, t.height, 0, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, bb)
        val f = if (linear) GLES30.GL_LINEAR else GLES30.GL_NEAREST
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, f)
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
     * rows) deep, where GL's own lines are a single pixel on many GPUs. Colours per end.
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
    fun flush(tex: Int, blend: Blend, fix: Int = 128, mode: Int = GLES30.GL_TRIANGLES) {
        if (count == 0) return
        when (blend) {
            Blend.OPAQUE -> GLES30.glDisable(GLES30.GL_BLEND)
            Blend.ALPHA -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_SRC_ALPHA, GLES30.GL_ONE_MINUS_SRC_ALPHA) }
            Blend.ADD -> { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_SRC_ALPHA, GLES30.GL_ONE) }
            Blend.ADD_FIXED -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendColor(0f, 0f, 0f, fix / 128f)
                GLES30.glBlendFunc(GLES30.GL_CONSTANT_ALPHA, GLES30.GL_ONE)
            }
            Blend.FADE_FIXED -> {
                GLES30.glEnable(GLES30.GL_BLEND)
                GLES30.glBlendColor(0f, 0f, 0f, fix / 128f)
                GLES30.glBlendFunc(GLES30.GL_CONSTANT_ALPHA, GLES30.GL_ONE_MINUS_CONSTANT_ALPHA)
            }
        }
        val prog = if (tex != 0) texProg else colProg
        GLES30.glUseProgram(prog)
        GLES30.glUniform4f(GLES30.glGetUniformLocation(prog, "uMvp0"), mvp[0], mvp[1], mvp[2], mvp[3])
        GLES30.glUniform4f(GLES30.glGetUniformLocation(prog, "uMvp1"), mvp[4], mvp[5], mvp[6], mvp[7])
        if (tex != 0) {
            GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glUniform1i(GLES30.glGetUniformLocation(prog, "uTex"), 0)
        }
        buf.clear(); buf.put(floats, 0, count); buf.position(0)
        GLES30.glBindVertexArray(vao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, vbo)
        GLES30.glBufferSubData(GLES30.GL_ARRAY_BUFFER, 0, count * 4, buf)
        GLES30.glDrawArrays(mode, 0, count / 8)
        GLES30.glBindVertexArray(0)
        count = 0
    }

    /** An offscreen 640x448 (or smaller) colour target, sampled linearly. */
    class Target(val width: Int, val height: Int) {
        val tex: Int
        val fbo: Int
        init {
            val ids = IntArray(1)
            GLES30.glGenTextures(1, ids, 0); tex = ids[0]
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glTexImage2D(GLES30.GL_TEXTURE_2D, 0, GLES30.GL_RGBA, width, height, 0, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, null)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
            GLES30.glGenFramebuffers(1, ids, 0); fbo = ids[0]
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, fbo)
            GLES30.glFramebufferTexture2D(GLES30.GL_FRAMEBUFFER, GLES30.GL_COLOR_ATTACHMENT0, GLES30.GL_TEXTURE_2D, tex, 0)
            GLES30.glClearColor(0f, 0f, 0f, 1f)
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, 0)
        }
        fun bind() {
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, fbo)
            GLES30.glViewport(0, 0, width, height)
        }
    }

    /** Draws [src] over the whole current target. Render-target textures are bottom-up in GL. */
    fun blit(src: Target, blend: Blend, fix: Int = 128, r: Float = 128f, g: Float = 128f, b: Float = 128f, a: Float = 128f) {
        sprite(0f, 0f, 640f, 448f, 0f, 1f, 1f, 0f, r, g, b, a)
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

    private companion object {
        const val VS = """#version 300 es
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
        // GS MODULATE: texel x vertex colour, 128 = 1.0, so a colour above 128 brightens.
        const val FS_TEX = """#version 300 es
            precision mediump float;
            uniform sampler2D uTex;
            in vec2 vUv;
            in vec4 vCol;
            out vec4 o;
            void main() { o = clamp(texture(uTex, vUv) * vCol, 0.0, 1.0); }"""
        // Untextured, the GS writes the vertex colour as it is: 255 is full there, so 128 on this
        // scale is half. Alpha keeps the blend scale, 128 = 1.0.
        const val FS_COL = """#version 300 es
            precision mediump float;
            in vec2 vUv;
            in vec4 vCol;
            out vec4 o;
            void main() { o = vec4(clamp(vCol.rgb * 0.5, 0.0, 1.0), clamp(vCol.a, 0.0, 1.0)); }"""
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

    fun width(s: String, scale: Float = 1f): Float {
        var w = 0f
        for (ch in s) w += (glyphs.width(index(ch)) - 3f) * scale
        return w + 3f * scale
    }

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
