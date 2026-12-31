// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import kotlin.math.hypot
import kotlin.math.min

/** The second-screen panel's two pages. */
internal enum class GamePanelPage { Gauges, Buttons }

/** What the panel's bar offers beside the clock. */
internal enum class GamePanelSwitch {
    /** The game has no gauges. */
    Hidden,
    ToButtons,
    ToGauges,

    /** The player wants the gauges and the game is not showing any yet. */
    Waiting,
}

/** The panel's decisions, apart from Android so that they can be tested. Times are in milliseconds. */
internal object GamePanelRules {
    /** Gauges stay up this long without a valid reading, which bridges a short scene change or a state load. */
    const val HOLD_MS = 3000L

    /** The time of something that has not happened. */
    const val NEVER = Long.MIN_VALUE

    /** The buttons show whenever there is nothing to read, whatever was chosen. */
    fun page(chosen: GamePanelPage, lastReading: Long, now: Long): GamePanelPage =
        if (chosen == GamePanelPage.Gauges && recent(lastReading, now)) GamePanelPage.Gauges else GamePanelPage.Buttons

    /** [lastSeen] is when a game with gauges was last known to run, with or without a valid reading. */
    fun switch(chosen: GamePanelPage, lastReading: Long, lastSeen: Long, now: Long): GamePanelSwitch = when {
        page(chosen, lastReading, now) == GamePanelPage.Gauges -> GamePanelSwitch.ToButtons
        !recent(lastSeen, now) -> GamePanelSwitch.Hidden
        chosen == GamePanelPage.Buttons -> GamePanelSwitch.ToGauges
        else -> GamePanelSwitch.Waiting
    }

    /**
     * Whether the next reading is due soon and not only now and then: while the gauges show, and also while they are to come
     * back, because until then the game shows what they draw.
     */
    fun readsSoon(switch: GamePanelSwitch, paused: Boolean): Boolean =
        !paused && (switch == GamePanelSwitch.ToButtons || switch == GamePanelSwitch.Waiting)

    fun recent(at: Long, now: Long): Boolean = at != NEVER && now - at <= HOLD_MS

    /** Whether road speed is in miles in a country (ISO 3166 code): the first choice of unit. */
    fun usesMiles(country: String): Boolean = country.uppercase(java.util.Locale.ROOT) in MILES

    private val MILES = setOf(
        "US", "GB", "LR", "AG", "AI", "AS", "BS", "BZ", "DM", "FK", "FM", "GD", "GG", "GU", "IM", "JE", "KN", "KY", "LC",
        "MH", "MP", "MS", "PR", "PW", "SH", "TC", "VC", "VG", "VI", "WS",
    )
}

/**
 * Which parts of a game's pictures are missing, and when to ask for them: at once, then 2, 4, 8, 16 and three times 30
 * seconds after the last attempt. A game has some of them in memory only in some scenes, and each attempt can make the
 * graphics thread wait.
 */
internal class PictureSearch {
    private var missing = 0
    private var attempts = 0
    private var lastAttempt = 0L
    private var asking = false

    val complete: Boolean get() = missing == 0

    /** Whether the disc's pictures are missing and an attempt may still bring them, the one that is running included. */
    val discToCome: Boolean get() = missing and DISC != 0 && (asking || attempts < 3)

    /** For another set of pictures, or only of these [parts] of them. */
    fun startOver(parts: Int = -1) {
        missing = missing or parts
        attempts = 0
    }

    /** Asks for what is missing as often once more, because the game is somewhere else now. */
    fun again() {
        missing = wanted()
        attempts = 0
    }

    /** The parts to ask for now, or 0. While one is [needed] it is asked for every ten seconds, also after the last attempt. */
    fun due(now: Long, needed: Boolean = false): Int {
        val wait = when {
            attempts == 0 -> return wanted()
            attempts <= 3 -> 1000L shl attempts
            needed -> 10_000L
            attempts == 4 -> 16_000L
            attempts <= 7 -> 30_000L
            else -> return 0
        }
        return if (now - lastAttempt >= wait) wanted() else 0
    }

    fun begin() {
        attempts++
        asking = true
    }

    /** An attempt has ended with some of the parts it [asked] for [left]. */
    fun end(asked: Int, left: Int, now: Long) {
        missing = (missing and asked.inv()) or left
        lastAttempt = now
        asking = false
    }

    /** A disc that did not match will not match later, so it gets three attempts. */
    private fun wanted(): Int = if (attempts < 3) missing else missing and DISC.inv()

    private companion object {
        const val DISC = GamePanelNative.DISC_PART or GamePanelNative.LASTING_PART
    }
}

/** Says when pictures that the game goes on painting have to be loaded again: after a change, and at most every two seconds. */
internal class Repainting {
    private var loaded = 0
    private var lastLoad = GamePanelRules.NEVER

    /** [painted] is [GameGauges.painted]. True once for a change, which counts as loaded from then on. */
    fun due(painted: Int, now: Long): Boolean {
        if (painted == 0 || painted == loaded || (lastLoad != GamePanelRules.NEVER && now - lastLoad < 2000)) return false
        loaded = painted
        lastLoad = now
        return true
    }

    /** For a load that brought nothing, or whose pictures were dropped. */
    fun again() {
        loaded = 0
    }
}

/**
 * Leaves the map of a scene on the page until that of the scene beside it is there, and with it the values that go with
 * it. [P] stands for the pictures, which a test has none of.
 */
internal class MapChange<P : Any> {
    var oldStays = false
        private set
    private var arrived: P? = null

    /** Another scene has begun, [beside] the one that the page has a map of or not. */
    fun begin(beside: Boolean) {
        oldStays = beside
        arrived = null
    }

    /**
     * A load has ended, with all of the new scene's pictures or not, and [toCome] says whether there may be more later.
     * Returns the [pictures] if the page gets them at once.
     */
    fun loaded(pictures: P, all: Boolean, toCome: Boolean): P? {
        if (!oldStays) return pictures
        if (all || !toCome) arrived = pictures
        return null
    }

    /**
     * For each reading: changes the values of [ofMap] in the [next] one to those the page has [shown], or returns the new
     * pictures when they are there.
     */
    fun next(shown: GamePanelFrame, next: GamePanelFrame, ofMap: List<Field>): P? {
        if (!oldStays) return null
        val pictures = arrived
        if (pictures != null) begin(beside = false)
        else for (field in ofMap) next.values[field.ordinal] = shown[field]
        return pictures
    }
}

/** A finger that went down at a place in a view. It is a tap or a hold until it moves more than the [slop]. */
internal class Touch(private val downX: Float, private val downY: Float, private val slop: Int) {
    private var still = true

    /** Takes note of where the finger is now. Returns whether it has stayed in place so far. */
    fun at(x: Float, y: Float): Boolean {
        if (hypot(x - downX, y - downY) > slop) still = false
        return still
    }
}

/** What of a text there is room for in the panel's bar, and how much smaller than usual. */
internal data class BarText(val text: String, val scale: Float) {
    companion object {
        /** Stands between two parts of a text that make sense without each other. */
        const val GAP = "   "

        private val SCALES = listOf(1f, .95f, .9f, .85f, .8f, .75f)

        /** Makes a text smaller first, then leaves out its last parts, then cuts it. [width] measures a text at a scale. */
        fun fit(text: String, room: Float, width: (String, Float) -> Float): BarText {
            for (scale in SCALES) if (width(text, scale) <= room) return BarText(text, scale)
            if (GAP in text) return fit(text.substringBeforeLast(GAP), room, width)
            for (length in text.length - 1 downTo 3) {
                val cut = text.take(length).trimEnd() + "…"
                if (width(cut, SCALES.last()) <= room) return BarText(cut, SCALES.last())
            }
            return BarText("", 1f)
        }
    }
}

/**
 * Fits the drawing, laid out for [WIDTH] by [HEIGHT], into a view: one scale for both directions, centred. The rest of
 * the view belongs to the background, so the visible area is given in the drawing's own units too.
 */
internal class GamePanelFit(viewWidth: Int, viewHeight: Int, stretch: Boolean = false) {
    val scale: Float = min(viewWidth / WIDTH, viewHeight / HEIGHT)
    val scaleX: Float = if (stretch) viewWidth / WIDTH else scale
    val scaleY: Float = if (stretch) viewHeight / HEIGHT else scale
    val offsetX: Float = if (stretch) 0f else (viewWidth - WIDTH * scale) / 2
    val offsetY: Float = if (stretch) 0f else (viewHeight - HEIGHT * scale) / 2

    val left: Float get() = x(0f)
    val top: Float get() = y(0f)
    val right: Float get() = WIDTH - left
    val bottom: Float get() = HEIGHT - top

    /** A position in the view, in the drawing's units. */
    fun x(viewX: Float): Float = if (scaleX > 0) (viewX - offsetX) / scaleX else 0f
    fun y(viewY: Float): Float = if (scaleY > 0) (viewY - offsetY) / scaleY else 0f

    companion object {
        const val WIDTH = 1280f
        const val HEIGHT = 800f
    }
}
