// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What a marker on the map of Need for Speed stands for: GamePanels::RoadMark, in its order. An [event] can be won. */
internal enum class RoadMark(val label: String, val event: Boolean = false) {
    Rival("OTHER RACER"), Showcase("SHOWCASE"), SafeHouse("GARAGE"), CarLot("CAR LOT"), Paint("GRAPHICS SHOP"), Body("BODY SHOP"),
    Audio("SPECIALTIES SHOP"), Performance("PERFORMANCE SHOP"), Circuit("CIRCUIT", true), Sprint("SPRINT", true), Drag("DRAG", true),
    Drift("DRIFT", true), StreetX("STREET X", true), League("URL", true), OffRoad("SUV RACE", true),
    Knockout("LAP KNOCKOUT", true), Tollbooth("TOLLBOOTH", true), SpeedTrap("SPEEDTRAP", true), Blacklist("BLACKLIST RIVAL", true),
    HidingPlace("HIDING PLACE"), PursuitBreaker("PURSUIT BREAKER"), Camera("SPEED CAMERA"), Checkpoint("CHECKPOINT"), Shop("SHOP"),
    Police("POLICE"), Helicopter("HELICOPTER"), Start("START"), Finish("FINISH"), Roadblock("ROADBLOCK");

    /** Whether it moves. */
    val car get() = this == Rival || this == Police || this == Helicopter
}

/** What the game wants from him in a chase: GamePanels::RoadMilestone, in its order. */
internal enum class RoadMilestone(val label: String, val time: Boolean = false) {
    SpikeStrips("SPIKE STRIPS DODGED"), Length("CHASE LENGTH", true), Evasion("EVADE WITHIN", true), Bounty("BOUNTY"), CopsWrecked("COPS WRECKED"),
    CostToState("COST TO STATE"), Roadblocks("ROADBLOCKS DODGED"), CopsDamaged("COPS DAMAGED"), Infractions("INFRACTIONS"),
}

/** One of the [Field.Milestones], as GamePanels::MILESTONE_AT describes them. */
internal class RoadGoal(v: GamePanelFrame, index: Int) {
    private val panel = NeedForSpeedFrame(v)
    val kind = RoadMilestone.entries[panel.milestone(index)]
    val done = panel.reached(index)
    val now = panel.progress(index)
    val goal = panel.target(index)
}

/** The values of [Field.Chase]: GamePanels::RoadChase, in its order. */
internal enum class RoadChase { None, On, Cooldown }

/** One of the [Field.Nearby] markers of Need for Speed, which its reader keeps in place of the positions. */
internal class RoadSign(v: GamePanelFrame, private val index: Int) {
    private val panel = RoadFrame(v)

    /** Its place, in parts of the map's width from its middle. */
    val east = panel.markEast(index)
    val north = panel.markNorth(index)
    val color = panel.colour(index) or (255 shl 24)
    val kind = RoadMark.entries[panel.kind(index)]

    /** Whether the game leads the player there, and whether it is a race he has won. */
    val goal = panel.goal(index)
    val done = panel.done(index)

    /** Which way it heads, clockwise from the north, or -1. Only for the games that give it: see GamePanels::HEADING_AT. */
    val heading get() = if (index < RoadFrame.HEADINGS) panel.heading(index) else -1

    companion object {
        /** How many parts the map's width has. */
        const val MAP = 51200f
    }
}

/** One of the [Field.Board] cars in the table of a race of Need for Speed. */
internal class RoadRacer(v: GamePanelFrame, index: Int) {
    private val panel = RoadFrame(v)
    val name = panel.driver(index)

    /** How far he is behind the player, less than 0 when ahead, or null when the game does not say. In milliseconds or in the game's own unit of length. */
    val gap = panel.gap(index).takeIf { it != Int.MIN_VALUE }
    val own = panel.owner(index) == 1

    /** Whether he drives for the player: GamePanels::BOARD_CREW. */
    val crew = panel.owner(index) == 2
}
