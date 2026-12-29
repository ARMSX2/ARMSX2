// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.bugreport.SavestateAttempt

/** When the autosave a player asked for every so many minutes is due, and what to tell them about it. */
internal class IntervalAutosave {
    /** When the interval began: at the last autosave, or when the game was entered. 0 while it cannot run. */
    private var since = 0L

    /** When the memory card first kept the autosave that is due from being written, 0 when it has not. */
    private var refusedSince = 0L

    /**
     * Whether an autosave is due at [now], in milliseconds. Asked every few seconds. The interval starts anew
     * while the game is not [playing] (a menu is up, no game runs), so that going back into it does not save at
     * once for time spent in a menu.
     */
    fun due(now: Long, minutes: Int, playing: Boolean): Boolean {
        if (minutes <= 0 || !playing) {
            since = 0L
            refusedSince = 0L
            return false
        }
        if (since == 0L) {
            since = now
            return false
        }
        return now - since >= minutes * 60_000L
    }

    /**
     * What became of an autosave that was due, at [now], after the write: a save state takes real time, and an
     * interval begun before it would make the saves creep earlier. Returns the texts to show the player, if any.
     *
     * The core refuses a save while the game writes its memory card and for five seconds after, so then the
     * autosave stays due, and is only given up once the card has kept it out for [CARD_WAIT_MS].
     */
    fun done(result: SavestateAttempt.Result, now: Long): List<String> {
        if (result == SavestateAttempt.Result.MEMCARD_BUSY) {
            if (refusedSince == 0L) refusedSince = now
            if (now - refusedSince < CARD_WAIT_MS) return emptyList()
        }
        since = now
        refusedSince = 0L
        return when (result) {
            SavestateAttempt.Result.SAVED -> emptyList()
            SavestateAttempt.Result.MEMCARD_BUSY -> listOf("exitsave.failed.card", "autosave.failed")
            SavestateAttempt.Result.FAILED -> listOf("autosave.failed")
        }
    }

    private companion object {
        const val CARD_WAIT_MS = 60_000L
    }
}
