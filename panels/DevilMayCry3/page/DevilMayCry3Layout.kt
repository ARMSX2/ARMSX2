// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** What the player does with a button in Devil May Cry 3: GamePanels::DevilControl, in its order. */
internal enum class DevilControl {
    Melee, Style, Jump, Gun, LockOn, DevilTrigger, OtherGun, OtherMelee;

    /** The bit that the button he has for it has in the pad's own word. */
    fun bit(v: GamePanelFrame): Int = DevilMayCry3Frame(v).button(ordinal)
}

/** One of the weapons Dante, or Vergil, has with him in Devil May Cry 3, which its reader keeps in place of the positions. */
internal class DevilArm(v: GamePanelFrame, index: Int) {
    private val panel = DevilMayCry3Frame(v)

    /** Its number in the game: up to 4 for those for melee, and then the guns. Vergil's come after them. -1 when he has none there. */
    val number = if (panel.arm(index) < 0) -1 else panel.armNumber(index)

    /** The first is 0. */
    val level = if (panel.arm(index) < 0) 0 else panel.armLevel(index)
    val inHand = panel.arm(index) > 0 && panel.inHand(index)

    companion object {
        /** The two for melee come first, and then the two guns. Vergil has three for melee and the swords he throws. */
        const val COUNT = DevilMayCry3Frame.ARMS
        const val VERGILS = 10
    }
}

/**
 * A move of Devil May Cry 3. The game has its name only in a picture, and what to press only in a text, here in letters:
 * T, O, X, S and L for the buttons of melee, style, jump, gun and lock-on, F, B, l and r for the stick to the front, back, left
 * and right, D for any side, and a - for a pause. a is in the air, w at a wall, h to hold and m to press over and over.
 */
internal class DevilMove(
    /** The number of its text in the game. In those of Vergil it is 1000 less, as others of Dante have the same. */
    val number: Int,
    /** Which of the pictures has its name, and in which row. */
    val sheet: Int = 0,
    val cell: Int = 0,
) {
    private val known = MOVES[number]
    val name = known?.first.orEmpty()
    val input = known?.second.orEmpty()

    /** Whether this is the better version of another move, which has the same buttons. */
    fun replaces(other: DevilMove): Boolean = other.number != number && BETTER[other.number]?.contains(number) == true

    companion object {
        /** Those of the weapon first, and then those of the style. */
        fun all(v: GamePanelFrame): List<DevilMove> {
            val panel = DevilMayCry3Frame(v)
            return List(panel.moves + panel.styleMoves) { DevilMove(panel.moveNumber(it), panel.sheet(it), panel.cell(it)) }
        }

        private val BETTER = mapOf(
            20165 to setOf(20166), 20184 to setOf(20185), 20205 to setOf(20206, 20207), 20206 to setOf(20207), 20226 to setOf(20227),
            20228 to setOf(20229), 20244 to setOf(20245),
            21163 to setOf(21164), 21166 to setOf(21167), 21182 to setOf(21183), 21184 to setOf(21185), 21202 to setOf(21203),
            21204 to setOf(21205),
        )

        private val MOVES = mapOf(
            20162 to ("Rebellion Combo I" to "TTT"), 20163 to ("Rebellion Combo II" to "T-TT"),
            20164 to ("Helm Breaker" to "aT"), 20165 to ("Stinger" to "L+FT"), 20166 to ("Stinger: Level 2" to "L+FT"),
            20167 to ("High Time" to "L+BT"), 20168 to ("Million Stab" to "T-mT"), 20169 to ("Drive" to "hT"),
            20170 to ("Air Hike" to "aX"), 20181 to ("Cerberus Combo I" to "TTTTT"), 20182 to ("Cerberus Combo II" to "TT-TT"),
            20183 to ("Swing" to "aT"), 20184 to ("Revolver" to "L+FT"), 20185 to ("Revolver: Level 2" to "L+FT"),
            20186 to ("Windmill" to "L+BT"), 20187 to ("Satellite" to "TT-mT"), 20201 to ("A&R Combo I" to "TTTTT"),
            20202 to ("A&R Combo II" to "T-TT"), 20203 to ("A&R Combo III" to "T-T-T"), 20204 to ("Aerial Cross" to "aT"),
            20205 to ("Jet-Stream" to "L+FT"), 20206 to ("Jet-Stream: Level 2" to "L+FhT"),
            20207 to ("Jet-Stream: Level 3" to "L+FhT"), 20208 to ("Whirlwind" to "L+BT"),
            20209 to ("Million Slash" to "T-T-mT"), 20210 to ("Air Hike" to "aX"), 20221 to ("Tune-up" to "T"),
            20222 to ("Nevan Combo I" to "TT"), 20223 to ("Nevan Combo II" to "TlT"), 20224 to ("Nevan Combo III" to "TrT"),
            20225 to ("Air Play" to "aT"), 20226 to ("Reverb Shock" to "L+FT"), 20227 to ("Reverb Shock: Level 2" to "L+FT"),
            20228 to ("Bat Rift" to "L+BT"), 20229 to ("Bat Rift: Level 2" to "L+BhT"), 20230 to ("Jam Session" to "TlTmT"),
            20231 to ("Air Raid" to "aL+X"), 20232 to ("Thunder Bolt" to "aL+XS"), 20233 to ("Vortex" to "aL+XT"),
            20241 to ("Beowulf Combo I" to "TTT"), 20242 to ("Beowulf Combo II" to "TT-TT"), 20243 to ("Killer Bee" to "aT"),
            20244 to ("Straight" to "L+FT"), 20245 to ("Straight: Level 2" to "L+FT"), 20246 to ("Beast Uppercut" to "L+BT"),
            20247 to ("Rising Dragon" to "L+BTT"), 20248 to ("Hyper Fist" to "TT-mT"), 20249 to ("Air Hike" to "aX"),
            20311 to ("Dash" to "DO"), 20312 to ("Wall Hike" to "wDO"), 20313 to ("Sky Star" to "aDO"),
            20314 to ("Double Dash" to "DOO"), 20315 to ("Air Trick" to "L+FO"), 20316 to ("Triple Dash" to "DOOO"),
            20331 to ("Twosome Time" to "DO"), 20332 to ("Wild Stomp" to "mS"), 20333 to ("Rain Storm" to "aO"),
            20334 to ("Charge Shot" to "hS"), 20335 to ("Rapid Shot" to "mS"), 20336 to ("Fireworks" to "O"),
            20337 to ("Charge Shot" to "hS"), 20338 to ("Rapid Shot" to "mS"), 20339 to ("Gun Stinger" to "L+FO"),
            20340 to ("Point Blank" to "L+FOmO"), 20341 to ("Multi-lock" to "hO"), 20342 to ("Sphere" to "L+FO"),
            20343 to ("Acid Rain" to "L+FOmO"), 20344 to ("Trick Shot" to "O"), 20345 to ("Sniper" to "L+FO"),
            20346 to ("Reflector" to "L+FOmO"), 20347 to ("Hysteric" to "O"), 20348 to ("Grapple" to "L+FO"),
            20361 to ("Prop Shredder" to "O"), 20362 to ("Aerial Rave" to "aO"), 20363 to ("Sword Pierce" to "L+FO"),
            20364 to ("Dance Macabre" to "L+BO"), 20365 to ("Crazy Dance" to "L+BOmO"), 20366 to ("Flicker" to "O"),
            20367 to ("Crystal" to "L+FO"), 20368 to ("Million Carats" to "L+FOmO"), 20369 to ("Ice Age" to "L+BO"),
            20370 to ("Crossed Swords" to "O"), 20371 to ("Sky Dance" to "aO"), 20372 to ("Crawler" to "L+FO"),
            20373 to ("Twister" to "L+BO"), 20374 to ("Tempest" to "L+BOmO"), 20375 to ("Slash" to "O"),
            20376 to ("Air Slash" to "aO"), 20377 to ("Feedback" to "L+FO"), 20378 to ("Crazy Roll" to "L+FOmO"),
            20379 to ("Distortion" to "L+BO"), 20380 to ("Zodiac" to "O"), 20381 to ("The Hammer" to "aO"),
            20382 to ("Volcano" to "L+FO"), 20383 to ("Real Impact" to "L+BO"), 20384 to ("Tornado" to "L+BOmO"),
            20401 to ("Block & Charge" to "O"), 20402 to ("Release" to "L+FO"), 20403 to ("Air Block" to "aO"),
            20404 to ("Air Release" to "aL+FO"), 20405 to ("Ultimate" to "L+BO"), 20411 to ("Time Lag" to "L+O"),
            20421 to ("After-image" to "L+O"),
            21161 to ("Yamato Combo" to "TTT"), 21162 to ("Aerial Rave" to "aT"), 21163 to ("Rapid Slash" to "L+FT"),
            21164 to ("Rapid Slash: Level 2" to "L+FT"), 21165 to ("Upper Slash" to "L+BTT"),
            21166 to ("Judgement Cut" to "hT"), 21167 to ("Judgement Cut: Level 2" to "hT-T"),
            21181 to ("Beowulf Combo" to "TTT"), 21182 to ("Starfall" to "aT"), 21183 to ("Starfall: Level 2" to "aT"),
            21184 to ("Lunar Phase" to "L+FT"), 21185 to ("Lunar Phase: Level 2" to "L+FT"), 21186 to ("Rising Sun" to "L+BT"),
            21201 to ("Force Edge Combo" to "TTTT"), 21202 to ("Helm Breaker" to "aT"),
            21203 to ("Helm Breaker: Level 2" to "aT"), 21204 to ("Stinger" to "L+FT"), 21205 to ("Stinger: Level 2" to "L+FT"),
            21206 to ("High Time" to "L+BT"), 21207 to ("Round Trip" to "hT"),
            21261 to ("Summoned Swords" to "S"), 21262 to ("Spiral Swords" to "hS"), 21263 to ("Sword Storm" to "L+FS"),
            21264 to ("Blistering Swords" to "L+BS"),
            21311 to ("Air Trick" to "O"), 21312 to ("Trick Up" to "L+FO"), 21313 to ("Trick Down" to "L+BO"),
        )
    }
}
