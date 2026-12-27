// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue

/**
 * One switch for all games, stored under [key], and a choice of its own for a game that should differ. Keyed by
 * GameInfo.settingsKey, as the other settings of a game are.
 */
open class GameSwitch(private val key: String) {
    protected val gamePrefix = "$key.game."

    /** A menu can show the switch for all games beside a game's choice, which names it: both follow a change. */
    private var changes by mutableIntStateOf(0)

    fun global(): Boolean {
        changes
        return MainActivityRuntime.prefs.getBoolean(key, false)
    }

    fun setGlobal(on: Boolean) {
        MainActivityRuntime.prefs.edit().putBoolean(key, on).apply()
        changes++
    }

    /** The game's own choice, null while it follows the switch for all games. */
    fun ofGame(game: String?): Boolean? {
        if (game.isNullOrBlank()) return null
        val prefs = MainActivityRuntime.prefs
        return if (prefs.contains(gamePrefix + game)) prefs.getBoolean(gamePrefix + game, false) else null
    }

    /** Null goes back to the switch for all games. */
    fun setOfGame(game: String?, on: Boolean?) {
        if (game.isNullOrBlank()) return
        MainActivityRuntime.prefs.edit().apply {
            if (on == null) remove(gamePrefix + game) else putBoolean(gamePrefix + game, on)
        }.apply()
    }

    /** What goes for the game. */
    fun appliesTo(game: String?): Boolean = ofGame(game) ?: global()

    companion object {
        /** The choices in the order a menu steps through them: the switch for all games, On, Off. */
        val CHOICES: List<Boolean?> = listOf(null, true, false)

        fun step(from: Boolean?, by: Int): Boolean? = CHOICES[(CHOICES.indexOf(from) + by).mod(CHOICES.size)]
    }
}

/** Whether closing a game, or the app with the game open, writes its autosave first. */
object AutoSaveOnExit : GameSwitch("autoSaveOnExit")
