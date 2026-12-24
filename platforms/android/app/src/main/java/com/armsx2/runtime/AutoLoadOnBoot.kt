// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

/**
 * Whether a game starts from its last autosave: one switch for all games, and a choice of its own
 * for a game that should differ. Keyed by GameInfo.settingsKey, as the other settings of a game are.
 */
object AutoLoadOnBoot {
    private const val KEY = "autoLoadOnBoot"
    private const val GAME_PREFIX = "autoLoadOnBoot.game."

    fun global(): Boolean = MainActivityRuntime.prefs.getBoolean(KEY, false)

    fun setGlobal(on: Boolean) = MainActivityRuntime.prefs.edit().putBoolean(KEY, on).apply()

    /** The game's own choice, null while it follows the switch for all games. */
    fun ofGame(key: String?): Boolean? {
        if (key.isNullOrBlank()) return null
        val prefs = MainActivityRuntime.prefs
        return if (prefs.contains(GAME_PREFIX + key)) prefs.getBoolean(GAME_PREFIX + key, false) else null
    }

    /** Null goes back to the switch for all games. */
    fun setOfGame(key: String?, on: Boolean?) {
        if (key.isNullOrBlank()) return
        MainActivityRuntime.prefs.edit().apply {
            if (on == null) remove(GAME_PREFIX + key) else putBoolean(GAME_PREFIX + key, on)
        }.apply()
    }

    /** What the start of the game goes by. */
    fun appliesTo(key: String?): Boolean = ofGame(key) ?: global()

    /** Whether a game that is not identified yet may have to load its autosave: another app can start one that is not
     *  in the library, and which it is shows only once it runs. [appliesTo] then decides. */
    fun mayApply(): Boolean =
        global() || MainActivityRuntime.prefs.all.any { (key, value) -> key.startsWith(GAME_PREFIX) && value == true }

    /** The choices in the order a menu steps through them: the switch for all games, On, Off. */
    val CHOICES: List<Boolean?> = listOf(null, true, false)

    fun step(from: Boolean?, by: Int): Boolean? = CHOICES[(CHOICES.indexOf(from) + by).mod(CHOICES.size)]
}
