package com.armsx2.ui.ps2

import com.armsx2.MenuSfx

/**
 * PS2 Mode's menu sounds. Each event goes to the app's menu sound for it, so the sound setting and
 * any custom sounds the player has set still apply inside PS2 Mode.
 */
object Ps2Sounds {
    enum class Sfx { CURSOR, DECIDE, CANCEL, OPTION, ERROR }

    fun play(sfx: Sfx) {
        MenuSfx.play(
            when (sfx) {
                Sfx.CURSOR -> MenuSfx.Event.NAV
                Sfx.DECIDE -> MenuSfx.Event.SELECT
                Sfx.CANCEL -> MenuSfx.Event.BACK
                Sfx.OPTION -> MenuSfx.Event.POPUP_OPEN
                Sfx.ERROR -> MenuSfx.Event.POPUP_CLOSE
            },
        )
    }
}
