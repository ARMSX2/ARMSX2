// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import android.content.SharedPreferences
import com.armsx2.EmuState

/**
 * The clock level Auto holds for the running game, and the levels it remembers for each game: one for the
 * handheld's own screen, one for a TV. [AynClocks] judges the game and writes the clocks. One thread only.
 *
 * [start] is where a game nothing is remembered for begins on the handheld's screen. [serial] is the running game's,
 * null while there is none or it is not known yet.
 */
internal class AutoClockLevel(
    private val start: Int,
    private val prefs: () -> SharedPreferences,
    private val serial: () -> String?,
) {
    /** Clock steps below the top. */
    var level = 0
        private set

    /** The level that held this game's heat on a TV last time, until Auto has moved; -1 for none. */
    var tvLearned = -1
        private set

    /** The game the level is for, once its serial is known. */
    private var game: String? = null
    private var running = false

    /** The game is now in [state]. True when Auto starts over, for the caller to forget what it knows of the heat. */
    fun onState(state: EmuState, onTv: Boolean): Boolean {
        if (running == (state == EmuState.RUNNING)) return false
        running = !running
        game = serial()
        level = if (onTv) 0 else game?.let { remembered(GAME + it, MAX) }?.takeIf { it >= 0 } ?: start
        tvLearned = game?.let { remembered(TV_GAME + it, MAX_TV) } ?: -1
        return true
    }

    /**
     * Asks for the game's serial until it comes: Auto starts with the game's window, before the game has loaded far
     * enough to have one. True when that brought back a level for this screen, which is now [level].
     */
    fun learn(onTv: Boolean): Boolean {
        if (game != null) return false
        val key = serial() ?: return false
        game = key
        tvLearned = remembered(TV_GAME + key, MAX_TV)
        android.util.Log.w("ARMSX2", "Clocks: auto for $key${if (tvLearned >= 0) ", its TV level $tvLearned" else ""}")
        return false
    }

    /** Auto moves to [next] on the handheld's screen, with the game [late] or on time at the level it leaves. */
    fun step(next: Int, late: Boolean) {
        // The level that held full speed is the one remembered: after a step back up, this one.
        if (late) game?.let { remember(GAME + it, next) }
        level = next
    }

    /** Auto moves to [next] on a TV. */
    fun stepOnTv(next: Int) {
        tvLearned = -1
        level = next
    }

    /** The level has held the heat on a TV long enough to start from it next time. Returns the game, null if unknown. */
    fun rememberOnTv(): String? = game?.also { remember(TV_GAME + it, level) }

    private fun remembered(key: String, max: Int): Int =
        runCatching { prefs().getInt(key, -1) }.getOrDefault(-1).coerceIn(-1, max)

    private fun remember(key: String, level: Int) {
        runCatching { prefs().edit().putInt(key, level).apply() }
    }

    companion object {
        /** The highest level Auto goes to. */
        const val MAX = 7

        /** How far Auto may go on a TV, where keeping the picture is worth more speed than on the
         *  handheld: NHL on the Odin 3 (12-17) reached [MAX] in two minutes and still crept warmer. */
        const val MAX_TV = 10
        private const val GAME = "clocks.auto."
        private const val TV_GAME = "clocks.tv."
    }
}
