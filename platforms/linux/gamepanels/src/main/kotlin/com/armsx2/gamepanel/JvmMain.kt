// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.i18n.I18n

/**
 * Standalone JVM self-test that verifies every upstream PanelGame compiles, instantiates,
 * samples, renders a structurally valid GP2D stream (including BitmapShader textures and
 * async load revision advances), and handles taps without throwing.
 *
 * Run from platforms/linux/gamepanels:
 *   ../../android/gradlew run --args=--self-test
 */
fun main(args: Array<String>) {
    if (args.contains("--self-test")) {
        runSelfTest()
        return
    }
    println("ARMSX2 GamePanels runtime (${PanelGame.entries.size - 1} disc variants)")
    println("Usage: --self-test")
}

private fun runSelfTest() {
    val session = DesktopSession()
    val frame = GamePanelFrame()
    var tested = 0
    val uniqueClasses = HashSet<String>()
    var totalBytes = 0L

    for (entry in PanelGame.entries) {
        if (entry == PanelGame.None) continue
        frame.values.fill(0)
        frame.values[Field.Id.ordinal] = entry.ordinal
        frame.values[Field.Valid.ordinal] = 1
        frame.values[Field.Generation.ordinal] = entry.ordinal
        frame.values[Field.Health.ordinal] = 75
        frame.values[Field.Capacity.ordinal] = 100
        frame.values[Field.Speed.ordinal] = 120
        frame.values[Field.Gear.ordinal] = 3
        frame.values[Field.Revs.ordinal] = 5500
        frame.values[Field.RedLine.ordinal] = 7500
        frame.values[Field.DialEnd.ordinal] = 9000
        frame.values[Field.Rank.ordinal] = 2
        frame.values[Field.Cars.ordinal] = 6
        frame.values[Field.Lap.ordinal] = 1
        frame.values[Field.Laps.ordinal] = 3

        val res = session.update(
            values = frame.values,
            nowMs = 1000L + entry.ordinal * 100L,
            vmActive = true,
            isPaused = false,
            isOnScreen = true,
        )
        check((res.flags and DesktopSession.FLAG_SHOW_GAUGES) != 0) {
            "Expected FLAG_SHOW_GAUGES for $entry"
        }
        val (bytes, len) = session.render(1240, 1080, 44)
        validateStream(bytes, len, entry.name)
        session.tap(620f, 540f, false)

        session.gauges?.let { uniqueClasses += it::class.java.simpleName }
        totalBytes += len
        tested++
    }

    // Verify BitmapShader upload ordering (first use + reuse) and async load revision bump on identical frames.
    testTexturedBitmapShaderAndAsyncRevision()

    // Verify I18n keys, territory defaults, and unit toggling.
    check(I18n.get("secondScreen.gauges.tapZoom") == "TAP TO ZOOM")
    check(DesktopSession.defaultUsesMiles("US"))
    check(DesktopSession.defaultUsesMiles("GB"))
    check(DesktopSession.defaultUsesMiles("BS"))
    check(!DesktopSession.defaultUsesMiles("DE"))
    session.applyMiles(true)
    check(GamePanel.miles)
    GamePanel.toggleMiles()
    check(!GamePanel.miles)
    check(Paint().measureText("123 KM/H") > 0f)

    println("PASS: $tested disc variants (${uniqueClasses.size} unique gauge classes) rendered, avg ${totalBytes / tested} bytes/frame")
}

private fun testTexturedBitmapShaderAndAsyncRevision() {
    val session = DesktopSession()
    val frame = GamePanelFrame()
    val gta = PanelGame.SanAndreas
    frame.values[Field.Id.ordinal] = gta.ordinal
    frame.values[Field.Valid.ordinal] = 1
    frame.values[Field.Generation.ordinal] = 42
    frame.values[Field.Health.ordinal] = 100
    frame.values[Field.Capacity.ordinal] = 100
    frame.values[Field.Radar.ordinal] = 1800

    val u1 = session.update(frame.values, 2000L, vmActive = true, isPaused = true, isOnScreen = true)
    val rev1 = u1.revision
    val load = session.beginLoad(gta.ordinal, 42, 0, u1.loadMissing)
    check(load != null) { "Expected PendingLoad for GTA San Andreas" }
    val pixels = IntArray(64 * 64) { 0xff226688.toInt() }
    session.acceptTexture(load, "map", 64, 64, 0, pixels)
    session.finishLoad(load, u1.loadMissing, u1.loadChanged, 0, 2050L)

    // Identical paused frame after async finishLoad must report a newer revision.
    val u2 = session.update(frame.values, 2100L, vmActive = true, isPaused = true, isOnScreen = true)
    check(u2.revision != rev1) { "Async finishLoad must advance revision even on identical paused frame" }

    // First render uploads the BitmapShader texture BEFORE OP_DRAW_CIRCLE; second reuses cached bitmap.
    val hostCache = HashSet<Int>()
    val (b1, l1) = session.render(1240, 1080, 44)
    val stats1 = validateStream(b1, l1, "SanAndreas-textured-first", hostCache)
    check(stats1.bitmapUploads > 0 && stats1.bitmapShaders > 0) {
        "Expected BitmapShader upload and draw on first GTA textured frame (got $stats1)"
    }
    val (b2, l2) = session.render(1240, 1080, 44)
    val stats2 = validateStream(b2, l2, "SanAndreas-textured-reuse", hostCache)
    check(stats2.bitmapUploads == 0 && stats2.bitmapShaders > 0) {
        "Expected cached BitmapShader reuse on second GTA textured frame (got $stats2)"
    }
}

private data class StreamStats(val ops: Int, val bitmapUploads: Int, val bitmapShaders: Int)

private fun validateStream(
    buf: ByteArray,
    len: Int,
    label: String,
    knownBitmaps: MutableSet<Int> = HashSet(),
): StreamStats {
    check(len >= 8 && len <= buf.size) { "$label: invalid stream length $len" }
    var pos = 0
    fun u8(): Int {
        check(pos < len) { "$label: truncated u8 at $pos/$len" }
        return buf[pos++].toInt() and 0xff
    }
    fun i32(): Int {
        check(len - pos >= 4) { "$label: truncated i32 at $pos/$len" }
        val v = (buf[pos].toInt() and 0xff) or
            ((buf[pos + 1].toInt() and 0xff) shl 8) or
            ((buf[pos + 2].toInt() and 0xff) shl 16) or
            ((buf[pos + 3].toInt() and 0xff) shl 24)
        pos += 4
        return v
    }
    fun skip(n: Int) {
        check(n >= 0 && len - pos >= n) { "$label: truncated skip($n) at $pos/$len" }
        pos += n
    }
    fun readStr() = skip(i32())
    fun readPath() {
        val cmds = i32(); skip(cmds)
        val coords = i32(); skip(coords * 4)
    }

    var ops = 0
    var uploads = 0
    var bitmapShaders = 0

    fun readPaint() {
        i32() // color
        u8() // style
        i32() // strokeWidth
        u8(); u8(); u8() // cap, join, aa
        i32() // colorFilter
        when (val sh = u8()) {
            DrawStream.SHADER_NONE -> {}
            DrawStream.SHADER_LINEAR -> {
                skip(16)
                val n = i32(); skip(n * 4)
                if (u8() != 0) skip(n * 4)
            }
            DrawStream.SHADER_RADIAL -> {
                skip(12)
                val n = i32(); skip(n * 4)
                if (u8() != 0) skip(n * 4)
            }
            DrawStream.SHADER_BITMAP -> {
                val id = i32()
                u8(); u8() // tileX, tileY
                skip(16)
                check(id in knownBitmaps) { "$label: SHADER_BITMAP referenced unknown bitmap $id before upload" }
                bitmapShaders++
            }
            else -> error("$label: unknown shader kind $sh at $pos")
        }
    }

    check(i32() == DrawStream.MAGIC) { "$label: bad magic" }
    check(i32() == DrawStream.VERSION) { "$label: bad version" }

    while (pos < len) {
        ops++
        when (val op = u8()) {
            DrawStream.OP_CLEAR_BITMAPS -> knownBitmaps.clear()
            DrawStream.OP_UPLOAD_BITMAP -> {
                val id = i32(); val w = i32(); val h = i32()
                check(w > 0 && h > 0) { "$label: invalid bitmap dims ${w}x${h}" }
                skip(w * h * 4)
                knownBitmaps += id
                uploads++
            }
            DrawStream.OP_SAVE, DrawStream.OP_RESTORE -> {}
            DrawStream.OP_TRANSLATE, DrawStream.OP_SCALE -> skip(8)
            DrawStream.OP_SCALE_PIVOT -> skip(16)
            DrawStream.OP_ROTATE -> skip(4)
            DrawStream.OP_ROTATE_PIVOT -> skip(12)
            DrawStream.OP_CLIP_RECT -> skip(16)
            DrawStream.OP_CLIP_PATH -> readPath()
            DrawStream.OP_DRAW_COLOR -> skip(4)
            DrawStream.OP_DRAW_PAINT -> readPaint()
            DrawStream.OP_DRAW_RECT -> { skip(16); readPaint() }
            DrawStream.OP_DRAW_ROUND_RECT -> { skip(24); readPaint() }
            DrawStream.OP_DRAW_CIRCLE -> { skip(12); readPaint() }
            DrawStream.OP_DRAW_LINE -> { skip(16); readPaint() }
            DrawStream.OP_DRAW_PATH -> { readPath(); readPaint() }
            DrawStream.OP_DRAW_TEXT -> { skip(12); u8(); u8(); readStr(); skip(4); readStr() }
            DrawStream.OP_DRAW_BITMAP -> {
                val id = i32()
                check(id in knownBitmaps) { "$label: OP_DRAW_BITMAP referenced unknown bitmap $id" }
                u8(); skip(16); skip(16); u8(); skip(4)
            }
            else -> error("$label: unknown opcode $op at $pos/$len")
        }
    }
    check(pos == len) { "$label: stream ended at $pos != $len" }
    return StreamStats(ops, uploads, bitmapShaders)
}
