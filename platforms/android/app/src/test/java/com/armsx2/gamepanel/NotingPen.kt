// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import java.util.Locale

/**
 * A pen that takes notes of what a page draws in [height] units, to see whether all of it is there and can be read. In a test
 * of the app a text has no width, because Android's classes are empty there. What goes directly to the canvas is not noted, and
 * no line is, because the canvas cuts a grid off.
 */
internal class NotingPen(height: Float, pictures: Pictures = Pictures(emptyMap())) : Pen() {
    class Text(val text: String, val size: Float, val left: Float, val right: Float, val y: Float) {
        /** Nothing here goes far below its line, as there are only capitals and digits. */
        val top get() = y - size * .72f
        val bottom get() = y + size * .02f

        override fun toString() = "\"$text\" of $size at $left, $y"
    }

    class Shape(val left: Float, val top: Float, val right: Float, val bottom: Float) {
        override fun toString() = "$left, $top to $right, $bottom"
    }

    /** One of the game's letters: the part of the picture that it is, and where it was drawn. */
    class Letter(val picture: String, val left: Int, val top: Int, val right: Int, val bottom: Int, val at: Shape, val color: Int)

    val texts = ArrayList<Text>()
    val letters = ArrayList<Letter>()
    val shapes = ArrayList<Shape>()

    /** How far what goes to the canvas is turned, in degrees clockwise. */
    val turns = ArrayList<Float>()

    // What [enlarged] makes of a place: first times [k], then this much further.
    private var k = 1f
    private var movedX = 0f
    private var movedY = 0f

    init {
        this.canvas = Canvas()
        this.pictures = pictures
        right = GamePanelFit.WIDTH
        top = (GamePanelFit.HEIGHT - height) / 2
        bottom = GamePanelFit.HEIGHT - top
    }

    /** Draws a page again and forgets what was there. */
    fun page(gauges: GameGauges, v: GamePanelFrame) {
        texts.clear()
        letters.clear()
        shapes.clear()
        turns.clear()
        places.clear()
        gameFont = gauges.gameFont
        with(gauges) { draw(v) }
    }

    fun has(text: String) = texts.any { it.text == text }

    /** Taps on a text, where it is drawn. */
    fun tapOn(text: String, held: Boolean = false): Boolean {
        val at = texts.first { it.text == text }
        return tap((at.left + at.right) / 2, (at.top + at.bottom) / 2, held)
    }

    private fun note(x: Float, y: Float, x2: Float, y2: Float) {
        if (x == x2 || y == y2) return // nothing to see
        shapes += Shape(minOf(x, x2) * k + movedX, minOf(y, y2) * k + movedY, maxOf(x, x2) * k + movedX, maxOf(y, y2) * k + movedY)
    }

    override fun enlarged(k: Float, x: Float, y: Float, toX: Float, toY: Float, draw: () -> Unit) {
        val before = Triple(this.k, movedX, movedY)
        movedX += (toX - x * k) * this.k
        movedY += (toY - y * k) * this.k
        this.k *= k
        super.enlarged(k, x, y, toX, toY, draw)
        this.k = before.first
        movedX = before.second
        movedY = before.third
    }

    override fun rotated(degrees: Float, x: Float, y: Float, draw: () -> Unit) {
        turns += degrees
        super.rotated(degrees, x, y, draw)
    }

    override fun label(
        s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align, bold: Boolean, width: Float, font: GameFont?, face: Typeface?,
    ): Float {
        val before = letters.size
        val wide = super.label(s, x, y, size, color, align, bold, width, font, face)
        if (s.isBlank()) return wide
        // In a test of the app a Paint does not keep the size either.
        val plain = if (paint.textSize > 0) paint.textSize else maxOf(size, font?.least ?: 0f)
        val drawn = if (letters.size == before) plain else size
        val from = x - if (align == RIGHT) wide else if (align == CENTER) wide / 2 else 0f
        val text = if (font?.capitals == true) s.uppercase(Locale.ROOT) else s
        texts += Text(text, drawn * k, from * k + movedX, (from + wide) * k + movedX, y * k + movedY)
        return wide
    }

    override fun letter(name: String, left: Int, top: Int, right: Int, bottom: Int, x: Float, y: Float, w: Float, h: Float, color: Int) {
        super.letter(name, left, top, right, bottom, x, y, w, h, color)
        letters += Letter(name, left, top, right, bottom, Shape(x, y, x + w, y + h), color)
    }

    override fun box(x: Float, y: Float, w: Float, h: Float, color: Int, corner: Float) {
        super.box(x, y, w, h, color, corner)
        note(x, y, x + w, y + h)
    }

    override fun disc(x: Float, y: Float, radius: Float, color: Int) {
        super.disc(x, y, radius, color)
        note(x - radius, y - radius, x + radius, y + radius)
    }

    override fun picture(name: String, x: Float, y: Float, w: Float, h: Float, color: Int): Boolean {
        val there = super.picture(name, x, y, w, h, color)
        if (there) note(x, y, x + w, y + h)
        return there
    }
}

/** Does something as on phones in Persian and in Arabic, which have digits of their own. */
internal fun inOtherLanguages(action: () -> Unit) {
    val before = Locale.getDefault()
    try {
        for (language in listOf("fa", "ar-EG")) {
            Locale.setDefault(Locale.forLanguageTag(language))
            action()
        }
    } finally {
        Locale.setDefault(before)
    }
}

/** A tap on a page as it is drawn for a reading, in the height of a Retroid Pocket Duo's. Returns whether something is there. */
internal fun GameGauges.tapped(
    v: GamePanelFrame, x: Float, y: Float, held: Boolean = false, pictures: Pictures = Pictures(emptyMap()),
): Boolean {
    val pen = NotingPen(896f, pictures)
    pen.page(this, v)
    return pen.tap(x, y, held)
}
