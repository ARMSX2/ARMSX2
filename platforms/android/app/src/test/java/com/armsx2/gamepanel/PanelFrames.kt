// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What the frames of the tests are made with. */
internal interface FrameValues {
    fun frame(vararg values: Pair<Field, Int>) =
        GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    /** Puts numbers where the frame has its positions, as most games have something else there. */
    fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    /** The same with a text, as [GamePanelFrame.text] takes it. */
    fun GamePanelFrame.put(at: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + at + i / 4] += c.code shl i % 4 * 8 }
    }

    val driving: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Health to 176, Field.Armour to 150, Field.Money to 859176488, Field.Hour to 23, Field.Minute to 58, Field.Wanted to 6,
        Field.Vehicle to 1, Field.Speed to 288, Field.Condition to 1000, Field.Clip to -1,
    )
    val race: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Speed to 388, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Rank to 12, Field.Cars to 12,
        Field.Lap to 120, Field.Laps to 200, Field.LapTime to 1234567, Field.LastLap to 1234567, Field.BestLap to 1234567, Field.Shown to 31,
        Field.Throttle to 100, Field.Turbo to 1, Field.Boost to 120, Field.Fuel to 80, Field.Tank to 100,
    )
    val leon: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Health to 2400, Field.Capacity to 2400, Field.PartnerHealth to 600, Field.PartnerCapacity to 1200, Field.Money to 99999999,
        Field.Weapons to 1, Field.Clip to 100, Field.Magazine to 100, Field.Reserve to 888, Field.CaseColumns to 15, Field.CaseRows to 8,
        Field.Room to -1, Field.Selected to 0, Field.Points to (47 or (100 shl 8)),
    )
    val kratos: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Health to 200, Field.Capacity to 200, Field.Magic to 200, Field.MagicCap to 200, Field.Rage to 100, Field.Money to 9999999,
        Field.Eyes to 17, Field.Feathers to 17,
    )
    val nitrous: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Speed to 240, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Nitrous to 1000, Field.Turbo to 1,
        Field.Boost to 900, Field.Rank to 12, Field.Cars to 12, Field.Lap to 10, Field.Laps to 12, Field.LapTime to 599999, Field.BestLap to 599999,
    )
    val chase: Array<Pair<Field, Int>> get() = arrayOf(
        Field.Chase to 1, Field.ChaseTime to 599999, Field.Police to 30, Field.Wrecked to 120, Field.Damaged to 120, Field.Backup to 100000,
        Field.Caught to 1000, Field.Cost to 999999, Field.Bounty to 999999, Field.Milestones to 4, Field.Heat to 5900, Field.SlowMotion to 1000,
    )
}

/**
 * The frames of one page's games, for the tests that go over all pages. The page class XGauges has an object XFrames beside
 * its test.
 */
internal interface PanelFrames : FrameValues {
    /** Each page with the largest values it can have, and with others that change what is on it. */
    fun usual(): List<Pair<PanelGame, GamePanelFrame>>

    /** The same for the pages that have a second arrangement for a high page. */
    fun arranged(): List<Pair<PanelGame, List<GamePanelFrame>>> = emptyList()

    /** The games whose page loads a picture again while he plays. */
    val repainting: Set<PanelGame> get() = emptySet()

    /** Why there are no frames, in the few cases where [usual] and [arranged] are both empty. */
    val noFrames: String? get() = null

    companion object {
        val all: List<PanelFrames> by lazy {
            (PanelGame.entries - PanelGame.None).associateBy { it.gauges!!().javaClass.simpleName.removeSuffix("Gauges") }.map { (page, game) ->
                val name = "${PanelFrames::class.java.packageName}.${page}Frames"
                runCatching { Class.forName(name).getField("INSTANCE").get(null) as PanelFrames }
                    .getOrElse { throw AssertionError("$game has no frames: an object ${page}Frames beside the test of its page", it) }
                    .also {
                        if (it.usual().isEmpty() && it.arranged().isEmpty() && it.noFrames == null) {
                            throw AssertionError("$game has no frames: ${page}Frames is empty")
                        }
                    }
            }
        }
    }
}
