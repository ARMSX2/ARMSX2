// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.bugreport.GameControl

/** What a stop does after trying the autosave that goes before it. */
internal enum class ExitAutosave {
    /** Shut the game down. */
    CLOSE,

    /** Not saved: the game kept its memory card busy. */
    CARD_BUSY,

    /** Not saved, for any other reason. */
    FAILED;

    companion object {
        /** Writes the autosave with [save]. [mustClose] is true once the game is to be shut down whether it is saved or not. */
        fun run(
            save: () -> Boolean,
            memcardBusy: () -> Boolean,
            control: GameControl,
            mustClose: () -> Boolean,
            now: () -> Long = { System.currentTimeMillis() },
            sleep: (Long) -> Unit = { Thread.sleep(it) },
        ): ExitAutosave {
            save()
            return CLOSE
        }
    }
}
