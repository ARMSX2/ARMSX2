package com.armsx2.ui.ps2

/**
 * What the GL scene draws behind PS2 Mode's Compose screens, read on the GL thread: System
 * Configuration's room turns its ring of cubes to the focused item, and stays up for every list
 * opened inside it; Version Information's rows (and PS2 Mode's other lists of rows and pages) stand
 * beside the main menu's ring of orbs on black. Set in one place, from the lists open ([Ps2Overlay]).
 */
object Ps2Room {
    enum class Kind { NONE, SYSCONF, ORBS, CARDS, CD }

    @Volatile var kind = Kind.NONE

    /** The Browser is open, under whichever of its screens: the scene under it is kept black. */
    @Volatile var underBrowser = false

    /**
     * The Browser's memory cards ([Kind.CARDS]), drawn by the scene in 3D as the BIOS draws them
     * ([Ps2CardStage]): each card's centre across at rest, the one flown into or out of, when the
     * flight in or back started (System.nanoTime, or 0), and the room's colour (0 for the grey).
     */
    @Volatile var cardXs = FloatArray(0)
    @Volatile var cardYs = FloatArray(0)
    /** How large the cards stand: 1 in the Browser's one row, smaller in a grid of many. */
    @Volatile var cardSize = 1f
    @Volatile var cardChosen = -1
    @Volatile var cardOpenAt = 0L
    @Volatile var cardCloseAt = 0L
    @Volatile var roomColour = 0

    /**
     * How far the room's haze covers the cards (0 to 1) for a dialog over them, as it covers them when
     * one is flown into: the dialog stands in the room alone, never on a card or its name.
     */
    @Volatile var veil = 0f

    /** BIOS frames since [start] (System.nanoTime): the card flight's clock, shared by the scene and the Browser. */
    fun flightFrames(start: Long, now: Long = System.nanoTime()): Float = (now - start) / 1e9f * FIELDS

    /** The scene has drawn the cards: the Browser's own room and cards stand aside for it. */
    val cardsDrawn = androidx.compose.runtime.mutableStateOf(false)

    /** The scene has drawn the CD Player's room: the CD screen's own stand-in room stands aside for it. */
    val cdDrawn = androidx.compose.runtime.mutableStateOf(false)

    /**
     * Bumped when System Configuration is opened from the main menu: the room comes up as the BIOS
     * brings it then, and only then (back from a list inside it, or after a game, it is already up).
     */
    @Volatile var entryToken = 0

    /** The System Configuration list the entry last played for. */
    @Volatile var enteredLevel: Any? = null

    /** How many items the open list has, and which is focused. */
    @Volatile var count = 1
    @Volatile var focus = 0

    /** The focused item is being changed. */
    @Volatile var editing = false

    /** Frames the GL scene has drawn of System Configuration's room since it opened: the text keeps time with it. */
    @Volatile var roomFrames = 0f

    /** When System Configuration was last opened from the main menu (System.nanoTime). */
    @Volatile var enteredAt = 0L

    /**
     * System Configuration on its way back to the main menu (set from the lists), and the scene
     * having played the way out. The way out is the way in backwards, as the BIOS plays it: the
     * scene counts [roomFrames] down from [EXIT] to 0 (the text fading out over its first 9, the
     * cubes shrinking away over the next 40, the veil coming back over the last 80, the tunnel
     * darkening over the last 40), and the main menu shows at 0.
     */
    @Volatile var exiting = false
    @Volatile var exitDone = false
    const val EXIT = 89f

    /**
     * System Configuration coming up from the main menu: the BIOS takes no presses until its text is
     * there (it ignores them); a few seconds at most, should the scene not be drawing.
     */
    fun entering(): Boolean = kind == Kind.SYSCONF && !exiting && roomFrames < TEXT_TO &&
        System.nanoTime() - enteredAt < 2_500_000_000L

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
