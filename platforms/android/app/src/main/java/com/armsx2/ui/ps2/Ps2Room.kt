package com.armsx2.ui.ps2

/**
 * What the GL scene draws behind PS2 Mode's Compose screens, set by the screen showing and read on
 * the GL thread: System Configuration's room turns its ring of cubes to the focused item; Version
 * Information's rows (and PS2 Mode's other lists of rows and pages) stand beside the main menu's
 * ring of orbs on black.
 */
object Ps2Room {
    enum class Kind { NONE, SYSCONF, ORBS }

    @Volatile var kind = Kind.NONE

    /** How many items the open list has, and which is focused. */
    @Volatile var count = 1
    @Volatile var focus = 0

    /** The focused item is being changed. */
    @Volatile var editing = false
}
