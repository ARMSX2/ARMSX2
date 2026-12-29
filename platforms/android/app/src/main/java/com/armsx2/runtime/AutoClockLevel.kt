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
    private var inGame = false

    /** The game is now in [state]. True when a new one starts, and Auto with it: a pause is still the same game. */
    fun onState(state: EmuState, onTv: Boolean): Boolean {
        val before = inGame
        inGame = state == EmuState.RUNNING || (inGame && state == EmuState.PAUSED)
        if (!inGame || before) return false
        game = null
        level = if (onTv) 0 else start
        tvLearned = -1
        return true
    }

    /**
     * Asks which game runs, and takes up what is remembered for it. Asked again and again: Auto starts with the game's
     * window, before the game has loaded far enough to have a serial, and another game can follow with no stop seen
     * between. True when [level] is now the one remembered for the handheld's screen.
     */
    fun learn(onTv: Boolean): Boolean {
        val key = serial() ?: return false
        if (key == game) return false
        game = key
        tvLearned = remembered(TV_GAME + key, MAX_TV)
        val learned = if (onTv) -1 else remembered(GAME + key, MAX)
        if (learned >= 0) level = learned
        android.util.Log.w("ARMSX2", "Clocks: auto for $key" + (if (tvLearned >= 0) ", its TV level $tvLearned" else "") +
            (if (learned >= 0) ", its level $learned" else ""))
        return learned >= 0
    }

    /** Auto moves to [next] on the handheld's screen, with the game [late] or on time at the level it leaves. */
    fun step(next: Int, late: Boolean) {
        // The level a late game was given back is the one remembered. A late game can also be stepped down, for heat.
        if (late && next < level) game?.let { remember(GAME + it, next) }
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
