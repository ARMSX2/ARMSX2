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

    /** Frames the GL scene has drawn of System Configuration's room since it opened: the text keeps time with it. */
    @Volatile var roomFrames = 0f

    /** The console's fields a second: the BIOS's frame counter's rate. */
    const val FIELDS = 59.94f

    /**
     * System Configuration opened from the main menu, in frames from the press, as the BIOS runs it:
     * the tunnel brightens over the first 40, the veil clears over the first 80, the cubes grow from
     * nothing over frames 40-80, and the text fades in over frames 80-90.
     */
    const val LIFT_TO = 40f
    const val VEIL_TO = 80f
    const val CUBES_FROM = 40f
    const val CUBES_TO = 80f
    const val TEXT_FROM = 80f
    const val TEXT_TO = 90f
}
