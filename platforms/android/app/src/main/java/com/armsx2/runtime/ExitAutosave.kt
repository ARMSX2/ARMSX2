// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.EmuState
import com.armsx2.bugreport.GameControl
import com.armsx2.bugreport.SavestateAttempt
import com.armsx2.ui.InGameOverlay

/** What the core's VM does: VMState in pcsx2/VMManager.h, in the same order. */
internal enum class CoreState {
    SHUTDOWN, INITIALIZING, RUNNING, PAUSED, STOPPING;

    /** There is a game to save and to ask the player about, and it is not ending. */
    val hasGame: Boolean get() = this == RUNNING || this == PAUSED
}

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
         * frames after the last write, six seconds of a 50 Hz game at full speed and thirty at a fifth
         * of it.
         */
        private const val CARD_WAIT_MS = 30_000L

        /**
         * Whether what the core runs as [coreName] ("SLUS-21621 (A422BB13)", its serial and CRC) can have save states,
         * which are named after it: not the BIOS, a disc without a serial, or a GS dump.
         */
        fun canSave(coreName: String, arcade: Boolean, dump: Boolean): Boolean =
            !dump && InGameOverlay.gameKey(coreName, arcade) != null

        /**
         * Whether the open game is saved as the app goes out of sight. Not if the player [isBack] before it came to
         * that, as he would wait for it. Not in [hardcore] mode, which loads no save state. Not while the state
         * asked for with the launch is still [toBeLoaded]: the game is in its opening then, and an autosave of that
         * would be loaded in place of the one the player left.
         */
        fun saveOutOfSight(isBack: Boolean, core: CoreState, hardcore: Boolean, toBeLoaded: Boolean): Boolean =
            !isBack && core.hasGame && !hardcore && !toBeLoaded

        /**
         * Writes the autosave with [save]. The core refuses one while the card is busy, and that count
         * only goes down while the game runs, so a paused game is let run until the card is free, then
         * held and saved. The game is to be shut down whether it is saved or not once [restarting], when a
         * restart or another launch was asked for, and once it has ended by itself, which [core] tells.
         */
        fun run(
            save: () -> Boolean,
            memcardBusy: () -> Boolean,
            control: GameControl,
            restarting: () -> Boolean,
            core: () -> CoreState,
            now: () -> Long = { System.currentTimeMillis() },
            sleep: (Long) -> Unit = { Thread.sleep(it) },
        ): ExitAutosave {
            val mustClose = { restarting() || !core().hasGame }
            val result = SavestateAttempt.run(save, memcardBusy, control, mustClose, CARD_WAIT_MS, now, sleep)
            return when {
                result == SavestateAttempt.Result.SAVED || mustClose() -> CLOSE
                result == SavestateAttempt.Result.MEMCARD_BUSY -> CARD_BUSY
                else -> FAILED
            }
        }

        /**
         * Whether the player is asked about a game that was not saved. By the time that can be done the game can have
         * ended by itself, in the [app]'s eyes or in the [core]'s, or another stop be under way ([stopping]).
         */
        fun canAsk(stopping: Boolean, app: EmuState, core: CoreState): Boolean =
            !stopping && app != EmuState.STOPPED && core.hasGame
    }
}
