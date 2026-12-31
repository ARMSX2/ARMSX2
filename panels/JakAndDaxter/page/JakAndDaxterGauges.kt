// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.RadialGradient
import android.graphics.Shader
import kotlin.math.min

internal class JakAndDaxterGauges : GameGauges() {
    override val bar = BarColours(BRONZE, ICE, GOLD)

    private val larger = LargerLetters(
        GameFont("letters", GameFont.Rows(32, *CHARS.chunked(10).mapIndexed { i, row ->
            GameFont.Row(i * 32, row, *IntArray(row.length * 2) { (it + 1) / 2 * 24 })
        }.toTypedArray()), 26f, 29f, scale = SCALE, blur = .64f),
    )

    override fun pictures(textures: Map<String, Bitmap>) = larger.of(textures)

    override fun recolour(name: String, pixels: IntArray) {
        if (name != "palm" || pixels.size != 32 * 32) return
        // The corners are sky. Reject isolated flecks before enlarging this silhouette.
        val solid = IntArray(pixels.size) { if (pixels[it] == pixels[0]) 0 else 1 }
        for (y in 0..31) for (x in 0..31) {
            var ink = 0
            for (row in maxOf(y - 1, 0)..minOf(y + 1, 31))
                for (col in maxOf(x - 1, 0)..minOf(x + 1, 31)) ink += solid[row * 32 + col]
            val alpha = ((ink - 3) * 85).coerceIn(0, 255)
            pixels[y * 32 + x] = (alpha shl 24) or 0x5a2417
        }
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("letters" in pictures) {
            if ("cell" in pictures && "orbit" in pictures) add(Item.Goal)
            if ("orb" in pictures) add(Item.Money)
            if ("fly" in pictures) add(Item.Score)
        }
    }

    override fun Pen.ground() {
        canvas.drawColor(BRONZE)
        if (bottom <= 0f) return
        val sea = at(506f)
        fill(-1)
        paint.shader = RadialGradient(1020f, sea, 790f, SKY, null, Shader.TileMode.CLAMP)
        canvas.drawRect(left, top, right, sea, paint)
        paint.shader = LinearGradient(0f, sea, 0f, at(662f), 0xff198387.toInt(), 0xff063741.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, sea, right, bottom, paint)
        paint.shader = null
        for (i in 0..17) {
            val x = 655f + (i * 139) % 560
            val y = sea + i * 7f * tall
            line(x, y, x + 20f + i * 4, y, 0x77fff3bb, 1f + i / 5f)
        }
        // Faceted stacks on the horizon, behind the Scout Fly.
        stack(805f, 440f, 74f, 524f)
        stack(913f, 472f, 47f, 515f)
        stack(1063f, 338f, 174f, 548f)
        stack(1000f, 485f, 104f, 602f)
        fill(-1)
        paint.shader = LinearGradient(545f, 0f, 1100f, 0f, 0xff591909.toInt(), 0x00591909, Shader.TileMode.CLAMP)
        canvas.drawRect(left, top, right, bottom, paint)
        paint.shader = null

        path.rewind()
        path.moveTo(left - 25f, at(658f))
        path.cubicTo(350f, at(584f), 790f, at(704f), right + 25f, at(634f))
        path.lineTo(right + 25f, bottom + 20f)
        path.lineTo(left - 25f, bottom + 20f)
        path.close()
        fill(-1)
        paint.shader = LinearGradient(0f, at(632f), 0f, bottom, 0xff762509.toInt(), BRONZE, Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        paint.shader = null
        rim(13f)
        line(498f, at(683f), 498f, at(782f), COPPER, 4f)
        line(501f, at(685f), 501f, at(781f), BRONZE, 3f)

        path.rewind()
        path.moveTo(941f, at(-180f))
        path.cubicTo(1408f, at(164f), 1348f, at(628f), 911f, at(910f))
        path.lineTo(right + 350f, bottom + 90f)
        path.lineTo(right + 350f, top - 240f)
        path.close()
        fill(BRONZE)
        canvas.drawPath(path, paint)
        rim(68f)

        path.rewind()
        path.moveTo(8f, at(245f))
        path.quadTo(310f, at(236f), 830f, at(245f))
        path.quadTo(310f, at(254f), 8f, at(245f))
        fill(COPPER)
        canvas.drawPath(path, paint)
    }

    private fun Pen.stack(x: Float, y: Float, width: Float, base: Float) {
        path.rewind()
        path.moveTo(x, at(base))
        path.lineTo(x + width * .18f, at(y + 9))
        path.lineTo(x + width * .76f, at(y))
        path.lineTo(x + width, at(base))
        fill(0xff943c1d.toInt())
        canvas.drawPath(path, paint)
        path.rewind()
        path.moveTo(x + width * .32f, at(base))
        path.lineTo(x + width * .43f, at(y + 5))
        path.lineTo(x + width * .76f, at(y))
        path.lineTo(x + width, at(base))
        fill(0xff532326.toInt())
        canvas.drawPath(path, paint)
        line(x - 8, at(base), x + width + 4, at(base), 0xfffae6b7.toInt(), 4f)
    }

    private fun Pen.rim(width: Float) {
        stroke(0xff2a0904.toInt(), width + 6)
        canvas.drawPath(path, paint)
        stroke(0xffffc15b.toInt(), width)
        canvas.drawPath(path, paint)
        stroke(0xff8e3009.toInt(), width * .84f)
        paint.shader = LinearGradient(960f, at(56f), 1100f, at(670f), 0xff863009.toInt(), COPPER, Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        paint.shader = null
        stroke(0x66863414, width * .58f)
        canvas.drawPath(path, paint)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = JakAndDaxterFrame(v)
        picture("palm", 1062f, at(209f), 125f, 138f * tall)
        picture("palm", 893f, at(416f), 65f, 62f * tall)
        words(data.area, 36f, 72f, 113f, ICE, 995f)
        cell(77f, 183f)
        val cells = words("${data.cells}/${data.cellLimit}", 142f, 183f, 70f, IVORY, 140f)
        words("CELLS", 158f + cells, 183f, 54f, ICE, 155f)
        orb(484f, 183f)
        val orbs = words("${data.orbs}/${data.orbLimit}", 533f, 183f, 70f, IVORY, 252f)
        words("ORBS", 548f + orbs, 183f, 54f, ICE, 140f)

        val size = grow(236f, 270f)
        picture("fly", 988f - size / 2, at(326f) - size / 2, size, size)
        val count = data.goals.coerceIn(0, if (data.flies < 7) 2 else 3)
        if (count == 0) {
            // No discovered jobs here. The pause menu also gives the totals across all areas.
            words("TOTAL ORBS", 100f, 432f, 54f, ICE, 350f)
            words("${data.totalOrbs}/2000", 477f, 432f, 59f, IVORY, 310f)
            words("TOTAL FLIES", 100f, 525f, 54f, ICE, 350f)
            words("${data.totalFlies}/112", 477f, 525f, 59f, IVORY, 310f)
        }
        for (i in 0 until count) {
            val y = 312f + i * 103f
            socket(y)
            val job = data.objective(i)
            words(job, 100f, y, if (job.length > 28) 53f else 61f, GOLD, 754f)
        }
        if (data.flies < 7 || count == 0) {
            val y = 312f + count * 103f
            if (data.flies < 7) socket(y)
            val width = words("SCOUT FLIES", 100f, y, 61f, GOLD, 410f)
            words("${data.flies}/7", 132f + width, y, 67f, LIME, 140f)
        } else {
            words("7/7", 950f, 427f, 52f, LIME, 108f)
        }

        cell(80f, 718f)
        val gate = when (data.gate) {
            20 -> "FIRE CANYON"
            45 -> "LEVITATOR"
            72 -> "LAVA TUBE"
            else -> ""
        }
        val total = if (gate.isEmpty()) data.totalCells.toString() else "${data.totalCells}/${data.gate}"
        val route = when {
            gate.isEmpty() -> "POWER CELLS"
            data.totalCells >= data.gate -> "$gate READY"
            else -> gate
        }
        words(total, 148f, 704f, 83f, LIME, 300f)
        words(route, 148f, 763f, 44f, ICE, 326f)
        orb(573f, 718f)
        words(data.balance.toString(), 635f, 704f, 83f, LIME, 265f)
        words("ORBS TO SPEND", 635f, 763f, 44f, ICE, 310f)
    }

    private fun Pen.socket(y: Float) {
        disc(54f, at(y + 3), 32f, BRONZE)
        disc(54f, at(y), 31f, COPPER)
        disc(54f, at(y + 1), 28f, 0xffa54716.toInt())
        disc(54f, at(y), 23f, 0xff401508.toInt())
    }

    private fun Pen.cell(x: Float, y: Float) {
        picture("cell", x - 58, at(y) - 58, 116f, 116f)
        for (i in listOf(-1, 1)) {
            picture("orbit", x - 17 + i * 40, at(y) - 17, 34f, 34f)
            picture("orbit", x - 17, at(y) - 17 + i * 40, 34f, 34f)
        }
    }

    private fun Pen.orb(x: Float, y: Float) {
        picture("orb", x - 46, at(y) - 46, 92f, 92f)
    }

    private fun Pen.words(s: String, x: Float, y: Float, height: Float, color: Int, width: Float): Float {
        if (s.isEmpty()) return 0f
        val pixels = pictures.width(LETTERS, s)
        val h = height * tall
        // Long area names shrink to fit the rim in the fallback font. Keep them centred as the panel grows.
        if (pixels <= 0) return label(s, x, at(y) + min(h * .31f, 29f), h, color, bold = true, width = width)
        val scale = min(height / LETTERS.height, width / pixels)
        val top = at(y) - h / 2
        pictures.text(canvas, LETTERS, s, x + 4f, top + 6f, scale * LETTERS.width, h, 0xff1a0804.toInt())
        pictures.text(canvas, LETTERS, s, x, top, scale * LETTERS.width, h, color)
        return scale * pixels
    }

    private companion object {
        const val SCALE = 3
        const val CHARS = "__________" + "________'_" + "_________-" + "./01234567" + "89_______A" + "BCDEFGHIJKLMNOPQRSTUVWXYZ"
        val LETTERS = Sheet(
            "letters", CHARS, 10, 24 * SCALE, 32 * SCALE, shaped = true, gap = 2 * SCALE, space = 10 * SCALE, loose = true,
        )
        val BRONZE = 0xff350e06.toInt()
        val COPPER = 0xffff9b34.toInt()
        val ICE = 0xff92eaff.toInt()
        val GOLD = 0xffffdf32.toInt()
        val IVORY = 0xfffff1c4.toInt()
        val LIME = 0xffdaff31.toInt()
        val SKY = intArrayOf(0xffffed96.toInt(), 0xffef803e.toInt(), 0xff9d351d.toInt(), BRONZE)
    }
}
