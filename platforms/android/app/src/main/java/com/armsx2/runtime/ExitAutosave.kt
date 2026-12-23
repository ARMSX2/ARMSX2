// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.bugreport.GameControl
import com.armsx2.bugreport.SavestateAttempt

/** What a stop does after trying the autosave that goes before it. */
internal enum class ExitAutosave {
    /** Shut the game down. */
    CLOSE,

    /** Not saved: the game kept its memory card busy. */
    CARD_BUSY,

    /** Not saved, for any other reason. */
    FAILED;

    companion object {
        /**
         * How long the game may run to finish with its memory card. The card counts as busy for 300
         * frames after the last write, six seconds of a 50 Hz game at full speed.
         */
        private const val CARD_WAIT_MS = 10_000L

        /**
         * Writes the autosave with [save]. The core refuses one while the card is busy, and that count
         * only goes down while the game runs, so a paused game is let run until the card is free, then
         * held and saved. [mustClose] is true once the game is to be shut down whether it is saved or
         * not: it ended by itself, or a restart or another launch was asked for.
         */
        fun run(
            save: () -> Boolean,
            memcardBusy: () -> Boolean,
            control: GameControl,
            mustClose: () -> Boolean,
            now: () -> Long = { System.currentTimeMillis() },
            sleep: (Long) -> Unit = { Thread.sleep(it) },
        ): ExitAutosave {
            val result = SavestateAttempt.run(save, memcardBusy, control, mustClose, CARD_WAIT_MS, now, sleep)
            return when {
                result == SavestateAttempt.Result.SAVED || mustClose() -> CLOSE
                result == SavestateAttempt.Result.MEMCARD_BUSY -> CARD_BUSY
                else -> FAILED
            }
        }
    }
}
