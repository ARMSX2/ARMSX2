// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Rect
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The pages in the least height, and in the heights that the lower screens of a Retroid Pocket Duo and of an Ayn Thor have below the bar. */
class PageHeightTest {
    private fun frame(vararg values: Pair<Field, Int>) =
        GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private val driving = arrayOf(
        Field.Health to 176, Field.Armour to 150, Field.Money to 859176488, Field.Hour to 23, Field.Minute to 58, Field.Wanted to 6,
        Field.Vehicle to 1, Field.Speed to 288, Field.Condition to 1000, Field.Clip to -1,
    )
    private val walking = arrayOf(Field.Health to 9, Field.Money to 7, Field.Clip to 500, Field.Reserve to 10876)
    private val race = arrayOf(
        Field.Speed to 388, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Rank to 12, Field.Cars to 12,
        Field.Lap to 120, Field.Laps to 200, Field.LapTime to 1234567, Field.LastLap to 1234567, Field.BestLap to 1234567, Field.Shown to 31,
        Field.Throttle to 100, Field.Turbo to 1, Field.Boost to 120, Field.Fuel to 80, Field.Tank to 100,
    )
    private val licence = arrayOf(
        Field.Speed to 5, Field.Gear to 1, Field.DialEnd to 12000, Field.LapTime to 1000, Field.BestLap to -1, Field.Shown to 20,
        Field.GoldTime to 134400, Field.SilverTime to 138000, Field.BronzeTime to 148800,
    )
    private val leon = arrayOf(
        Field.Health to 2400, Field.Capacity to 2400, Field.PartnerHealth to 600, Field.PartnerCapacity to 1200, Field.Money to 99999999,
        Field.Weapons to 1, Field.Clip to 100, Field.Magazine to 100, Field.Reserve to 888, Field.CaseColumns to 15, Field.CaseRows to 8,
        Field.Room to -1, Field.Selected to 0, Field.Points to (47 or (100 shl 8)),
    )
    private val kratos = arrayOf(
        Field.Health to 200, Field.Capacity to 200, Field.Magic to 200, Field.MagicCap to 200, Field.Rage to 100, Field.Money to 9999999,
        Field.Eyes to 17, Field.Feathers to 17,
    )
    private val nitrous = arrayOf(
        Field.Speed to 240, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Nitrous to 1000, Field.Turbo to 1,
        Field.Boost to 900, Field.Rank to 12, Field.Cars to 12, Field.Lap to 10, Field.Laps to 12, Field.LapTime to 599999, Field.BestLap to 599999,
    )
    private val chase = arrayOf(
        Field.Chase to 1, Field.ChaseTime to 599999, Field.Police to 30, Field.Wrecked to 120, Field.Damaged to 120, Field.Backup to 100000,
        Field.Caught to 1000, Field.Cost to 999999, Field.Bounty to 999999, Field.Milestones to 4, Field.Heat to 5900, Field.SlowMotion to 1000,
    )
    private val relics = arrayOf(*kratos, Field.Weapons to 6, Field.Keys to 1, Field.Trident to 1, Field.Spell to 1)

    /** Each page with the largest values it can have, and with others that change what is on it. */
    private val pages: List<Pair<PanelGame, GamePanelFrame>> = CITIES.flatMap { listOf(it to frame(*driving), it to frame(*walking), it to frame(Field.Clip to -1)) } + listOf(
        PanelGame.Tenkaichi3 to frame(Field.Health to 100000, Field.FoeHealth to 9999).put(0, 100000, 37000, 100000, 1, 700000, 199999),
        PanelGame.TekkenTag to frame(Field.TimeLeft to 99)
            .put(0, 38, 1000, 1000, 5, 1, 900, 4, 0, 0, 12, 999, 1000, 5, 4, 2)
            .put(15, "LONGFIGHTR").put(18, "LONGFIGHTR"),
        PanelGame.TekkenTagJapan to frame(Field.TimeLeft to -1)
            .put(0, 38, 1000, 1000, -1, 0, 0, 38, 500, 600, -1, 0, 0, 1, 0, 0),
        PanelGame.PaRappa2 to frame(Field.Members to 1, Field.Rank to 72, Field.Score to 99999),
        PanelGame.PaRappa2Europe to frame(Field.Members to 2, Field.Score to 9999, Field.Shown to 3).put(0, -9999, 833, 633),
        PanelGame.WrathOfCortex to frame(
            Field.Score to 100, Field.PrimaryDone to 999, Field.Targets to 999, Field.Lives to 99, Field.Crystals to 25, Field.Progress to 106,
        ).put(0, "THE LONGEST NAME OF A LEVEL"),
        PanelGame.WrathOfCortexRevised to frame(Field.Score to 0, Field.Lives to 9).put(0, "BOSS"),
        PanelGame.Dokapon to frame(
            Field.Health to 9999, Field.Capacity to 9999, Field.Day to 6, Field.Members to 4, Field.Level to 99,
            Field.Rank to 4, Field.Money to -999999999,
        ).put(0, 999, 999, 999, 999, 999).put(11, "Alexander").put(25, "Supernova").put(39, "Explorer").put(53, "Navigator")
            .put(23, 99).put(37, 99).put(51, 99),
        PanelGame.Bully to frame(
            Field.Hour to 23, Field.Minute to 58, Field.Health to 240, Field.Capacity to 200, Field.Heat to 1000, Field.Money to 123456789,
        ),
        PanelGame.Nascar to frame(
            Field.Speed to 229, Field.Revs to 10500, Field.Rank to 43, Field.Gear to 4, Field.Lap to 999, Field.Laps to 999,
            Field.LastLap to 5999999, Field.BestLap to 90123, Field.LapTime to 124567,
        ),
        PanelGame.BurnoutRevenge to frame(
            Field.Speed to 899, Field.LapTime to 5999990, Field.Medal to 2, Field.AimCount to 5999990, Field.Boost to 1000, Field.Factor to 4,
        ),
        PanelGame.BurnoutRevengeEurope to frame(Field.Speed to 0, Field.Miles to 1, Field.AimCount to 152000, Field.Factor to 4),
        PanelGame.Budokai3 to frame(
            Field.Health to 7000, Field.Capacity to 7000, Field.FoeHealth to 1887, Field.FoeCapacity to 3000,
        ).put(0, 0, 133, 7000, 3912, 5, 3),
        PanelGame.SmackDown to frame(Field.Members to 6).also { v ->
            for (i in 0 until 6) v.put(i * 10, "ABCDEFGHIJKLMNOPQRSTUVWX").put(i * 10 + 6, i + 1, 100, 0x55, 0x30432)
        },
        PanelGame.SmackDownEurope to frame(Field.Members to 2).put(0, "Atlas").put(6, 1, 39, 0x52, 0x30432)
            .put(10, "Rival").put(16, 0, 3, 0x50, 0x33),
        PanelGame.FatalFrame to frame(
            Field.Health to 500, Field.Capacity to 500, Field.Held to 3, Field.Clip to 99, Field.Score to 99999999,
        ).put(0, 99, 99, 99, 99, 99, 99, 99, 1, 3, 3, 3, 10000, 9999),
        PanelGame.KungFuPanda to frame(
            Field.Health to 100, Field.Energy to 100, Field.Money to 9999999, Field.Scene to 0xc2065931.toInt(),
        ),
        PanelGame.GuitarHero to frame(
            Field.Score to 2147483647, Field.Factor to 8, Field.Progress to 10, Field.Shown to 1,
        ),
        PanelGame.JustCause to frame(
            Field.Altitude to 500, Field.Height to 205, Field.Reach to 99999, Field.Miles to 1,
            Field.Wanted to 5, Field.Heat to 3, Field.Points to 255,
        ),
        PanelGame.JustCauseEurope to frame(Field.Altitude to -1, Field.Reach to 1858, Field.Wanted to 2),
        PanelGame.HotPursuit to frame(
            Field.Rank to 8, Field.Cars to 8, Field.Lap to 9, Field.Laps to 12, Field.LapTime to 5999999,
            Field.BestLap to 81823, Field.Shown to 15,
        ),
        PanelGame.TekkenFour to frame(Field.TimeLeft to 99)
            .put(0, 5, 4, 1000, 5, 22, 1000, 5).put(7, "LONGFIGHTR").put(10, "LONGFIGHTR"),
        PanelGame.WarriorWithin to frame(
            Field.Health to 375, Field.Capacity to 375, Field.Magic to 6, Field.MagicCap to 6, Field.TimeLeft to 1000,
        ),
        PanelGame.WarriorWithinEurope to frame(
            Field.Health to 0, Field.Capacity to 175, Field.Magic to 0, Field.MagicCap to 4, Field.TimeLeft to 812, Field.Shown to 1,
        ),
        PanelGame.Fifa14 to frame(Field.LapTime to 7259000, Field.Score to 12, Field.Goals to 10, Field.Selected to 1).also { v ->
            for (side in 0..1) {
                val team = GamePanelFrame.POINT_COUNT + side * 192
                v.put(team, "TEST").put(team + 4, "Wanderers United")
                for (i in 1..11) v.put(team + 16 * i, "Long Name of a Player").put(team + 16 * i + 15, "99")
            }
        },
        PanelGame.Ultraman to frame(Field.Health to 1536, Field.FoeHealth to 1024, Field.TimeLeft to 180)
            .put(0, 1536, 1, 0, 0, 0, 0, 0, 0, 1024, 3, 127, 0, 0, 0, 0, 0, 4, 3),
        PanelGame.GranTurismo4 to frame(*race),
        PanelGame.GranTurismo4 to frame(*licence),
        PanelGame.ResidentEvil4 to frame(*leon),
        PanelGame.ResidentEvil4 to frame(Field.Room to -1, Field.Selected to -1, Field.CaseColumns to 10, Field.CaseRows to 6),
        PanelGame.GodOfWar2 to frame(*kratos),
        PanelGame.GodOfWar2 to frame(Field.Magic to -1, Field.Rage to -1),
        PanelGame.GodOfWar to frame(*relics).also { v ->
            for (i in 0 until 6) for ((j, value) in listOf(4, 11250, 12000).withIndex()) v.values[Field.Points.ordinal + 3 * i + j] = value
        },
        PanelGame.GodOfWar to frame(*kratos),
    )

    /** Puts numbers where the frame has its positions, as most games have something else there. */
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    /** The same with a text, as [GamePanelFrame.text] takes it. */
    private fun GamePanelFrame.put(at: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + at + i / 4] += c.code shl i % 4 * 8 }
    }

    /** The largest values in both parts of Dark Alliance. */
    private fun alliance(map: Int, arrows: Int) = frame(
        Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 9999, Field.MagicCap to 9999, Field.Level to 99, Field.Learning to map,
        Field.Experience to 0, Field.ExperienceCap to 9999999, Field.Money to 99999999, Field.Burden to 9999, Field.BurdenCap to 999,
        Field.HealthPotions to 999, Field.ManaPotions to 999, Field.Reserve to arrows, Field.Uncovered to map, Field.Quests to 64,
    )

    /** The same for the pages that have a second arrangement for a high page. */
    private val arranged: List<Pair<PanelGame, GamePanelFrame>> = listOf(
        PanelGame.Scarface to listOf(511, 127).flatMap { shown ->
            listOf(1, 0).map { car ->
                frame(
                    Field.Shown to shown, Field.Health to 100, Field.Capacity to 100, Field.Balls to 1000, Field.Raging to car, Field.Money to 99999999,
                    Field.Bank to 99999999, Field.Drugs to 9999, Field.CopHeat to 1000, Field.GangHeat to 1000, Field.Vehicle to car, Field.Speed to 288,
                    Field.Condition to 1000, Field.Held to 7, Field.Clip to 100, Field.Reserve to 9999, Field.Magazine to 12,
                )
            }
        },
        PanelGame.SpiderMan3 to listOf("Defeat the H-Bombers", "Find incriminating evidence and take it to the police station", "").flatMap { goal ->
            listOf(0, 1).map { indoors ->
                frame(
                    Field.Health to 1000, Field.Capacity to 1000, Field.Adrenaline to 1000, Field.HeroPoints to 99999, Field.Progress to 999,
                    Field.Indoors to indoors,
                ).put(45, goal)
            }
        },
        PanelGame.SpiderMan2 to listOf(frame(Field.Health to 1000, Field.Capacity to 1000, Field.Charging to 1000, Field.SlowMotion to 1000)),
        PanelGame.LegoBatman to listOf(
            frame(Field.Members to 2).also { v ->
                for ((i, value) in listOf(1, 0, 1, 0, 12, 12, 999999999, 1, 1, 1, 1, 1, 12, 12, 999999999, 3, 3840).withIndex()) v.values[Field.Points.ordinal + i] = value
            },
        ),
        PanelGame.ReturnOfTheKing to listOf(
            frame().put(0, 1, 1, 571, 1000, 111, 30, 3775, 10000),
            frame().put(0, 0, 0, 1000, 0, 0, 0, -1, -1),
        ),
        PanelGame.SinTzu to listOf(
            frame(Field.Members to 2).put(0, 2, 999, 999, 1, 999, 999, 5999, 1, 0, 1000, 100, 99, 0, 1, 1, 1000, 100, 99, 6),
            frame(Field.Members to 1).put(0, 2, 999, 999, -1, -1, -1, 5999, 1, 0, 1000, 100, 99, 0),
        ),
        PanelGame.CrashTwinsanity to listOf(
            frame().also { v -> for ((i, value) in listOf(100, 99, 0, 0, 16, 63, 100).withIndex()) v.values[Field.Points.ordinal + i] = value },
        ),
        PanelGame.HalfLife to listOf(
            frame(Field.Health to 100, Field.Armour to 100, Field.Weapons to 0xfffe, Field.Selected to 4)
                .also { v -> for (i in 0..15) v.values[Field.Points.ordinal + i] = 50 shl 16 or 250 },
        ),
        PanelGame.UltimateSpiderMan to listOf(
            frame(Field.Health to 1000, Field.Capacity to 1000, Field.Face to 2),
            frame(Field.Health to 1000, Field.Capacity to 1000, Field.Face to 2, Field.Foe to 3, Field.FoeHealth to 1000, Field.FoeCapacity to 1000),
        ),
        PanelGame.Colossus to listOf(0, 16).map { foe ->
            frame(
                Field.Health to 300, Field.Capacity to 300, Field.Stamina to 300, Field.StaminaCap to 300, Field.Foe to foe, Field.FoeHealth to 10000,
                Field.FoeCapacity to 10000, Field.Nearby to 1, Field.HorseAway to 9999,
            )
        },
        PanelGame.Katamari to listOf(
            frame(Field.Diameter to 99999999, Field.StartDiameter to 100000, Field.GoalDiameter to 99900000),
            frame(Field.Diameter to 5000, Field.StartDiameter to 5000),
        ),
        PanelGame.Burnout3 to listOf(
            frame(Field.Speed to 330),
            frame(Field.Speed to 330, Field.Nearby to 1, Field.Boost to 125, Field.Factor to 1).put(0, 1500 shl 16),
            frame(Field.Speed to 8700, Field.Boost to 1000, Field.Factor to 4).put(5, 29, 40, 19),
        ),
        PanelGame.RogueGalaxy to listOf(0, 1).map { fight ->
            frame(Field.Money to 99999999, Field.InFight to fight, Field.Selected to 1, Field.Scene to 5).also { v ->
                for (i in 0 until 3) v.put(i * 9, i + 1, 99, if (i == 2) 0 else 9999, 9999, 999, 999, 999999, 999999, 1000)
            }
        },
        PanelGame.SnakeEater to listOf(
            frame(
                Field.Health to 255, Field.Capacity to 255, Field.Stamina to 30000, Field.StaminaCap to 30000, Field.Camo to 100, Field.Uniform to 1,
                Field.Face to 1,
            ),
            frame(Field.Camo to -100, Field.Uniform to -1, Field.Face to -1),
        ),
        PanelGame.RatchetClank to listOf(0, 1, 5, 15).map { count ->
            frame(
                Field.Health to 5, Field.Capacity to if (count > 1) 8 else 4, Field.Money to 9999999, Field.Weapons to count, Field.Selected to 0,
                Field.Held to if (count > 0) 10 else 0, Field.Scene to 16,
            ).also { v -> for (i in 0 until count) v.put(i * 2, 200 shl 16 or 200, i + 10 shl 16) }
        },
        PanelGame.Drakengard to listOf(DrakengardGaugesTest.frame()),
        PanelGame.SamuraiChamploo to listOf(SamuraiChamplooGaugesTest.frame()),
        PanelGame.BatmanBegins to listOf(BatmanBeginsGaugesTest.frame()),
        PanelGame.SonicHeroes to listOf(SonicHeroesGaugesTest.frame()),
        PanelGame.SonicUnleashed to listOf(SonicUnleashedGaugesTest.day(), SonicUnleashedGaugesTest.night(), SonicUnleashedGaugesTest.temple()),
        PanelGame.SonicRiders to listOf(SonicRidersGaugesTest.race(), SonicRidersGaugesTest.lesson()),
        PanelGame.SpiderMan2002 to listOf(SpiderMan2002GaugesTest.start(), SpiderMan2002GaugesTest.goblin(), SpiderMan2002GaugesTest.bombs(),
            SpiderMan2002GaugesTest.bombs(SpiderMan2002Gauges.KEYS to 0xff, SpiderMan2002Gauges.COUNT to 999)),
        PanelGame.EverybodysGolf4 to listOf(EverybodysGolf4GaugesTest.tee(), EverybodysGolf4GaugesTest.flight(), EverybodysGolf4GaugesTest.putt()),
        PanelGame.HotShotsGolfFore to listOf(EverybodysGolf4GaugesTest.tee(), EverybodysGolf4GaugesTest.flight(), EverybodysGolf4GaugesTest.putt(EverybodysGolf4Gauges.LEFT_UNIT to 6)),
        PanelGame.ApeEscape2 to listOf(ApeEscape2GaugesTest.park(), ApeEscape2GaugesTest.city(), ApeEscape2GaugesTest.trainer()),
        PanelGame.Manhunt2 to listOf(Manhunt2GaugesTest.ward(), Manhunt2GaugesTest.hunted()),
        PanelGame.Sopranos to listOf(SopranosGaugesTest.gym(), SopranosGaugesTest.street()),
        PanelGame.DownhillDomination to listOf(1, 10).map { riders ->
            frame().also { v ->
                val values = intArrayOf(99, 3599, 999999, 1000, 1000, 4, 99, riders, riders) + IntArray(riders) { if (it == 0) 0 else 1000 }
                for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
            }
        },
        PanelGame.KingdomHearts2 to listOf(0 to 0, 1 to 0, 0 to 2, 1 to 2, 0 to 1).map { (map, friends) ->
            frame(
                Field.Health to 100, Field.Capacity to 120, Field.Magic to 100, Field.MagicCap to 100, Field.Shown to 3, Field.Changed to 1,
                Field.Energy to 500, Field.Level to 9, Field.Condition to 1, Field.Scene to (18 shl 8), Field.Radar to map, Field.Members to friends,
            ).also { v -> for (i in 0 until friends) v.put(i * 3, 30 shl 16 or 40, 50 shl 16 or 100, i) }
        },
        PanelGame.RatchetClank3 to listOf(0, 2, 7, 20).map { count ->
            frame(
                Field.Health to 100, Field.Capacity to 100, Field.Money to 9999999, Field.Experience to 99999, Field.ExperienceCap to 99999,
                Field.Weapons to count, Field.Selected to 0, Field.Unexplored to count - 2,
            ).also { v -> for (i in 0 until count) v.put(i * 2, 200 shl 16 or 200, i + 10 shl 16 or (5 shl 8) or 50) }
        },
        PanelGame.DragonQuest8 to listOf(1, 2, 3, 4).flatMap { count ->
            listOf(-1 to 0, 4 to 0, -1 to 5).map { (foes, scene) ->
                frame(Field.Members to count, Field.Foes to foes, Field.Scene to scene, Field.Money to 99999999, Field.Bank to 99999000).also { v ->
                    for (i in 0 until count) {
                        v.put(7 * i, "JESSICAANGE").put(7 * i + 3, 999 shl 16 or 999, 999 shl 16 or 999, 9999999, (if (i == 3) 0x36 shl 16 else 0) or (4 shl 8) or 99)
                    }
                    if (foes < 0) v.put(28, "Farebury: Church") else for (i in 0 until foes) v.put(28 + 7 * i, "Hammerhood brownie boss").put(34 + 7 * i, 9)
                }
            }
        },
        PanelGame.ArmoredCore3 to listOf(0, 1, 2, 3, 4, 5).map { count ->
            frame(
                Field.Health to 9999, Field.Heat to 1999, Field.Energy to 100, Field.Weapons to count, Field.Selected to 0,
            ).also { v ->
                for (i in 0 until count) {
                    v.put(6 * i, if (i == 2) 0 else 999 shl 16 or 999, i).put(6 * i + 2, if (i == 2) "LASER BLADE" else "DECOY DISPENSER")
                }
            }
        },
        PanelGame.AceCombat5 to listOf(0, 1).map { arcade ->
            frame(
                Field.Speed to 2400, Field.Altitude to 65000, Field.TimeLeft to 599900, Field.Score to 99999, Field.Arcade to arcade, Field.Downed to 99,
                Field.Targets to 99, Field.Miles to 1, Field.Order to 7, Field.Clip to 999, Field.Reserve to 100, Field.Special to 100, Field.Capacity to 1000,
                Field.Selected to arcade, Field.Facing to 359, Field.Reach to 5000,
            ).put(0, "SP.WPN").put(2, -1, -32000 shl 16 or 32000, -32000 shl 16 or 32000)
        },
        PanelGame.Black to listOf(
            frame(
                Field.Health to 100, Field.Capacity to 100, Field.FirstAid to 3, Field.Weapons to 2, Field.Selected to 0, Field.Grenades to 9,
                Field.PrimaryDone to 10, Field.SecondaryAll to 25, Field.SecondaryDone to 25, Field.SecondaryWanted to 25,
            ).put(0, 200 shl 16 or 200, 999 shl 16 or 6).put(2, "MAC-10").put(7, 60 shl 16 or 60, 999 shl 16).put(9, "M16A2").put(14, "FULLY AUTOMATIC")
                .put(21, "HIGH VELOCITY").put(27, "DESTROY THE ENEMY COMMUNICATIONS CENTRE IN THE FOUNDRY").put(43, "TRENESKA BORDER CROSSING")
                .put(51, "BLACK OPS").put(57, *IntArray(5) { 10 shl 16 or 10 }).put(62, 12 shl 16 or 12),
            frame(Field.Health to 5, Field.Capacity to 100, Field.Weapons to 1).put(0, 12, 0).put(2, "GLOCK").put(62, 0xffff),
        ),
        PanelGame.FinalFantasyX to listOf(0 to 7, 1 to 7, 1 to 3, 1 to 1).map { (fight, count) ->
            frame(Field.InFight to fight, Field.Members to count, Field.Money to 999999999).also { v ->
                for (i in 0 until count) {
                    val here = if (i < 3) 1 shl 31 else 0
                    v.put(6 * i, "KIMAHRI").put(6 * i + 2, 99999 or (100 shl 17) or (99 shl 24) or here, 99999, 9999 shl 16 or 9999, 3 or (i shl 19))
                }
                if (fight == 0) return@also
                for (i in 0 until 6) v.put(42 + i, (0x8100 or (i shl 4) or i % 4 shl 16) or 1)
                for (i in 0 until 4) v.put(48 + 4 * i, "Garuda Mark Two")
            }
        },
        PanelGame.DirgeOfCerberus to listOf(4 to 128 * 16 + 1, 3 to 1, 1 to 0, 0 to 1).flatMap { listOf(1 to it, 3 to it) }.map { (gun, page) ->
            val (tasks, scene) = page
            frame(
                Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 100, Field.MagicCap to 100, Field.Materia to 1, Field.MateriaLevel to 3,
                Field.Ailments to 0x1e, Field.Level to 99, Field.Experience to 9999999, Field.ExperienceCap to 9999999, Field.Money to 9999999,
                Field.Chain to 99, Field.Selected to gun, Field.Killchains to 9999, Field.Accuracy to 100, Field.Criticals to 9999, Field.Tasks to tasks,
                Field.BagRows to 36, Field.Bagged to 50, Field.BagCap to 50, Field.Scene to scene, Field.East to 8000, Field.North to -8000,
                Field.Nearby to 8,
            ).also { v ->
                for (i in 0 until 4) v.put(i * 4 + 2, 150 shl 16 or 150, 9999 shl 16 or 0x21)
                for (i in 0 until 8) v.put(16 + i, (i % 4 shl 28) or (i * 900 shl 14) or i * 500)
                for (i in 0 until 4) v.put(24 + i, (i + 1 shl 24) or (999 shl 12) or 999)
            }
        } + frame(Field.Health to 1, Field.Capacity to 300, Field.Selected to -1, Field.Scene to 0x98 * 16 + 1),
        PanelGame.KingdomHearts to listOf(7 to 180, 7 to 63, 5 to 72, 1 to 180, 1 to 18).map { (party, most) ->
            frame(
                Field.Members to party, Field.Money to 9999999, Field.Secrets to 99, Field.SecretsCap to 99, Field.FoeHealth to if (most == 63) 0 else 99999,
                Field.FoeCapacity to if (most == 63) 0 else 99999,
            ).put(0, "Queen's Castle Hall East").put(6, 0x10000 + 20, 0, 9).also { v ->
                for (i in 0 until 3) {
                    val some = if (most < 72) 0 else 0x04030201
                    v.put(
                        9 + 11 * i, most shl 16 or most, most / 12 shl 16 or most / 12, (if (i == 0) 0x1000 else 8) or (100 shl 16), 360, 999999, 999 shl 16 or 999,
                        0x64, some, some * 2, some, some + 0x04040404,
                    )
                }
                for (i in 0 until 5) v.put(42 + i, 17 shl 16 or 17)
            }
        },
        PanelGame.ChampionsOfNorrath to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            frame(
                Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 9999, Field.MagicCap to 9999, Field.Level to 100, Field.Learning to map,
                Field.Experience to 0, Field.ExperienceCap to 9999999, Field.Money to 99999999, Field.Burden to 9999, Field.BurdenCap to 999,
                Field.HealthPotions to 999, Field.ManaPotions to 999, Field.Reserve to arrows, Field.Uncovered to map, Field.Quests to 64,
            ).put(0, 0x01020304, 0x05060708, 0x0b020901)
        },
        PanelGame.DarkAlliance to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            // All of the spells, or none.
            alliance(map, arrows).also { v -> if (map == 1) v.put(0, 0x04030201, 0x08070605, 0x0c0b0a09, 0x000f0e0d) }
        },
        PanelGame.DarkAlliance2 to listOf(0, 1).flatMap { map -> listOf(-1, 999).map { arrows -> map to arrows } }.map { (map, arrows) ->
            alliance(map, arrows).put(0, 0x56040302)
        },
        PanelGame.ModernCombat to listOf(0, 1).flatMap { car -> listOf(5, 2, 0).map { car to it } }.map { (car, weapons) ->
            frame(
                Field.Health to 1000, Field.Capacity to 1000, Field.Vehicle to car, Field.Condition to 1000, Field.Seats to 0xaaaa, Field.Held to if (weapons > 2) -1 else 8,
                Field.Clip to 9999, Field.Reserve to -1, Field.Weapons to weapons, Field.Kit to 5, Field.Pose to 2, Field.Played to 35999, Field.Score to 9999999,
                Field.Factor to 9, Field.Boost to 5000, Field.Effort to 0x6467, Field.TimeLeft to if (car == 0) 599999 else 0, Field.Radar to 180, Field.East to 2000,
                Field.North to 2000, Field.Facing to 359, Field.Nearby to 29,
            ).put(0, *IntArray(weapons) { 63 or (999 shl 6) or (999 shl 16) }).put(5, *IntArray(58) { if (it % 2 == 0) 2000 + it * 5 shl 16 or 2000 else 0xf00f80 or it % 5 + 1 })
        },
        PanelGame.CallOfDuty3 to listOf(0, 1).flatMap { tank -> listOf(999, 0, -1).map { tank to it } }.flatMap { listOf(it to 1, it to 0, it to 2) }.map { (of, dial) ->
            val (tank, rounds) = of
            frame(
                Field.Radar to dial, Field.Facing to 3599, Field.Nearby to 32, Field.Vehicle to tank, Field.Condition to 1000, Field.Pose to if (tank == 1) 0 else 2,
                Field.Clip to if (tank == 1) -1 else rounds, Field.Reserve to if (tank == 1) -1 else rounds, Field.Magazine to 30,
                Field.Grenades to if (tank == 1) -1 else rounds, Field.Special to if (tank == 1) -1 else rounds, Field.PrimaryDone to 0x55aaaa,
            ).put(0, *IntArray(64) { if (it % 2 == 0) (700 shl 16) else 0x8c0ff0 or it / 2 % 7 })
        },
        PanelGame.TalesOfTheAbyss to listOf(4, 6, 7).flatMap { listOf(it to 1, it to 2) }.map { (party, place) ->
            frame(Field.AbyssPlace to place, Field.Members to party, Field.East to 25600, Field.North to 25600, Field.Facing to 90)
                .put(34, "Daath, Headquarters of the Order of Lorelei").put(46, -1, 0x7ffffff).put(48, 0xf5414, 25600 shl 16 or 25600)
        }.plus(listOf(1, 4).flatMap { listOf(it to 0, it to 0x7) }.map { (party, foe) ->
            frame(Field.AbyssPlace to 3, Field.Members to party, Field.Selected to party - 1)
                .put(34, *IntArray(8) { if (it < 4 || foe != 0) 0x7630_0805 else 0 }).put(42, "Legretta the Quick").put(51, foe * 28571, foe * 28571, foe * 0x111)
        }).onEach { v ->
            for ((field, value) in listOf(Field.Money to 99999999, Field.Played to 3599999)) v.values[field.ordinal] = value
            for (i in 0 until v[Field.Members]) v.put(4 * i, 9999 shl 16 or 9999, 999 shl 16 or 999, 72893, (if (v[Field.AbyssPlace] == 3) 0xfff else 0x3f) or (i + 1 shl 12) or (200 shl 16) or (100 shl 24))
            v.put(28, *IntArray(6) { 0x10101010 })
        },
        PanelGame.DevilMayCry to listOf(0, 1000).flatMap { foe -> listOf(10, 0).map { foe to it } }.map { (foe, keys) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 999999999, Field.Held to 1,
                Field.Equipped to 3, Field.Weapons to if (keys > 0) 0x3ff else 0x88, Field.FoeHealth to foe, Field.FoeCapacity to foe, Field.Foe to 11,
                Field.Style to 5, Field.TimeLeft to if (keys > 0) 599999 else -1, Field.Tally to if (keys > 0) 999 else -1, Field.Scene to 0xa0219,
                Field.Room to if (keys > 0) 0x204 else -1,
            ).put(0, 99, 99, 99, 999, 999, 3, 0, 0, -100).put(11, *IntArray(keys) { 4 shl 8 or it })
        },
        PanelGame.DevilMayCry2 to listOf(0, 1000).flatMap { foe -> listOf(true, false).map { foe to it } }.map { (foe, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 999999999, Field.Held to 1,
                Field.Equipped to 3, Field.Weapons to if (much) 0xff else 0x28, Field.FoeHealth to foe, Field.FoeCapacity to foe, Field.Foe to 45,
                Field.Style to 5, Field.TimeLeft to if (much) 599999 else -1, Field.Scene to if (much) 17 else 19, Field.Room to if (much) 0 else -1,
            ).put(0, *IntArray(48) { if (much && it in 1..44) 99 else 0 }).put(48, 2, 3, 3, 0, 1, 2, 2, 3, 3, 3, 3, 6)
        },
        PanelGame.Xenosaga to listOf(1, 2, 3, 4, 6, -1, -2, -3).flatMap { size -> listOf(0, -1).map { size to it } }.map { (size, acts) ->
            // Below 0 it is a fight.
            val v = frame(Field.Members to kotlin.math.abs(size), Field.Money to 999999999, Field.Area to 803, Field.InFight to if (size < 0) 1 else 0, Field.Selected to acts)
            for (i in 0 until kotlin.math.abs(size)) v.put(i * 8, 0x80ff6303.toInt(), 9999 or (9999 shl 16), 999 or (999 shl 16), 9999999, 99999999, 9999 or (9999 shl 16), 9999 or (100 shl 16), 270 or (5 shl 16))
            if (size < 0) v.put(48, 0x0d0e0201, 0x0fff0307, 166 or (2 shl 16), -1, *IntArray(8) { 0x100000 or (it * 14) or (it * 16 shl 8) or (it % 2 shl 16) }, -1, -1, -1, 340 or (100 shl 16)) else v.put(48, *IntArray(12) { -1 })
        },
        PanelGame.FatalFrame3 to listOf(0, 1, 2).flatMap { who -> listOf(false, true).map { who to it } }.map { (who, much) ->
            frame(
                Field.Pilot to who, Field.Health to if (much) 99999 else 0, Field.Capacity to 99999, Field.Storey to if (much) 2 else -1, Field.Room to if (much) 0 else -1,
                Field.Held to who, Field.Score to if (much) 99999999 else 0, Field.TormentedLenses to if (who == 1) 0 else if (much) 0x3876 else 0x1fff,
                Field.TormentedCandle to if (much) 4 else 0, Field.TormentedFlash to if (who == 0) 99 else -1, Field.TormentedStone to if (who == 1) 500 else -1,
                Field.TormentedOrbs to intArrayOf(5, 0, 7)[who], Field.TormentedSpirit to 250,
            ).put(0, *IntArray(14) { if (much) -1 else 0 }).put(14, *IntArray(18) { if (much) 0x63636363 else 0 })
        },
        PanelGame.TrueCrime to listOf(0, 1, 2).flatMap { car -> (0..5).map { car to it } }.map { (car, held) ->
            frame(
                Field.Health to 1000, Field.Capacity to 1000, Field.Stamina to 1000, Field.StaminaCap to 1000, Field.Money to -99999999, Field.Rank to 7, Field.Progress to 1000,
                Field.Wanted to 1000, Field.Vehicle to car, Field.TrueCrimeSides to 0x01010101 * 250, Field.Held to if (held and 1 != 0) 40 else 0, Field.Clip to 999,
                Field.Magazine to 999, Field.TrueCrimeLeft to if (held and 2 != 0) 40 else 0, Field.TrueCrimeLeftClip to 999, Field.TrueCrimeLeftRoom to 999,
                Field.TrueCrimeStance to held, Field.East to 6900, Field.North to 23000, Field.Nearby to 20, Field.TrueCrimeSouth to 0xfffff, Field.TrueCrimeNorth to 0xfffff,
                Field.TrueCrimeGood to 999999, Field.TrueCrimeBad to 999999,
            ).put(0, *IntArray(40) { if (it % 2 == 0) (800 + it * 100 shl 16) or 1600 + it * 400 else 27 })
                .put(40, "FOLLOW THE SUSPECT TO THE HIDEOUT AND QUESTION HIM ABOUT BOMBS").put(56, "Semi-Auto Shotgun X")
        },
        PanelGame.Driver3 to listOf(0, 1).flatMap { car -> listOf(0, 1, 2).map { car to it } }.flatMap { (car, meters) ->
            (1..9).map { weapon ->
                frame(
                    Field.Health to 1000, Field.Capacity to 1000, Field.Heat to 1000, Field.Condition to 0, Field.Vehicle to car, Field.Speed to 199, Field.Miles to 1,
                    Field.Held to weapon, Field.Clip to 999, Field.Reserve to 9999, Field.Shown to if (meters == 1) 31 - 8 else 31, Field.TimeLeft to -599999,
                    Field.Chase to 1, Field.Scene to weapon % 4, Field.Nearby to 16, Field.DriverMeters to meters, Field.DriverFirst to 0x103e8, Field.DriverSecond to 0x403e8,
                ).put(0, *IntArray(32) { if (it % 2 == 0) (it * 900 shl 16) or (it * 400) else (it / 2 % 3 shl 16) or it * 11 })
                    .put(52, "The Gator's best friends").put(58, "The Gator's best friends")
            }
        },
        PanelGame.Onimusha3 to listOf(0, 1, 2, 3).flatMap { hero -> listOf(true, false).map { hero to it } }.map { (hero, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 9999999, Field.Level to 99,
                Field.Experience to 999, Field.ExperienceCap to 1000, Field.Orbs to 5, Field.OrbsCap to 5, Field.Special to intArrayOf(5, 0, 6, 0)[hero],
                Field.Clip to if (much) 99 else -1, Field.Held to intArrayOf(1, 0x11, 0x20, 0x28)[hero], Field.Scene to ((if (much) 1 else 16) or (hero shl 8)),
                Field.TimeLeft to if (much) 599900 else -1,
            ).put(1, *IntArray(21) { if (much) 0xfff5 else 0 }).put(22, *IntArray(6) { if (much) 99 else 0 }).put(28, *IntArray(36) { if (much) 0x160 + it shl 16 or 99 else 0 })
        },
        PanelGame.OnimushaDawn to listOf(true, false).flatMap { alone -> listOf(true, false).map { alone to it } }.map { (alone, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Money to if (much) 999999999 else 0, Field.Orbs to if (much) 999 else 0,
                Field.Experience to if (much) 999 else 0, Field.Style to if (much) 3 else 0, Field.Held to if (much) 1 else 0,
                Field.Scene to ((if (much) 7 else 63) or ((if (alone && much) 5 else 0) shl 6) or ((if (alone && !much) 5 else 2) shl 15)),
            ).put(0, *IntArray(32) { if (much) -1 else 0 }).put(32, *IntArray(12) { listOf(4000 shl 16 or 3000, 3000 shl 16 or 3000, if (much) 2000 shl 16 else 0, 0x0a64, 0x700640b5, 348250)[it % 6] })
                .put(44, *IntArray(20) { if (much) (0x6301 + 2 * it shl 16) or (0x6300 + 2 * it) else 0 })
        },
        PanelGame.Godfather to listOf(true, false).map { much ->
            frame(
                Field.Shown to if (much) 3 else 2, Field.Health to 4000, Field.Capacity to 4000, Field.Healing to 4000, Field.Money to 99999999, Field.Rank to 6,
                Field.Level to 50, Field.Progress to 1000, Field.East to 16384, Field.North to 11520, Field.Room to if (much) 6 else -1, Field.Heat to 5,
                Field.Chase to if (much) 1000 else -1, Field.Held to 26, Field.Clip to 75, Field.Reserve to 999, Field.Selected to if (much) 3 else -1,
            ).put(0, *IntArray(5) { 4 or (1 shl 8) }).put(5, *IntArray(11) { if (much) (it + 1) or (999 shl 8) or (3 shl 24) else 0 })
        },
        PanelGame.BeyondGoodAndEvil to listOf(true, false).map { much ->
            frame(
                Field.Health to if (much) 39 else 4, Field.Capacity to if (much) 40 else 4, Field.Money to 999999, Field.Held to 30, Field.BagRows to if (much) 40 else 4,
                Field.East to 320, Field.North to 880, Field.Storey to 4, Field.Mapped to if (much) 7 else 0, Field.Words to 9,
            ).put(0, 8, if (much) 1 else -1, 8, 8, 88, 5, 56).put(7, *IntArray(40) { if (much || it < 4) 0x28 or (if (it == 2) 0x200 else 0) or (9999 shl 16) else 0 })
        },
        PanelGame.Stuntman to listOf(1, 10, 11, 24).map { stunts ->
            frame(
                Field.Scene to if (stunts == 1) 8 else 6, Field.Level to 5, Field.Speed to 999, Field.Throttle to 1000, Field.LapTime to 5999990, Field.Shown to 7,
                Field.TimeLeft to 5999, Field.Score to 100, Field.StuntmanNeeded to 90, Field.StuntmanStunts to stunts, Field.StuntmanSign to (0x100 or (1 shl 18)),
            ).put(0, *IntArray(stunts) { (100 / stunts) or (it + 1 shl 8) or (it % 4 shl 18) }).put(32, "Moving Car Lorry Jump Again And")
        } + listOf(1, 2, 3, 0).map { test ->
            frame(
                Field.Scene to if (test == 0) 13 else 12, Field.Level to 7, Field.Speed to 999, Field.LapTime to 5999990, Field.BestLap to if (test == 3) 5999990 else 0,
                Field.Shown to 3, Field.TimeLeft to 5999, Field.Event to test, Field.Gate to 999, Field.Gates to 999, Field.Lap to 99, Field.Laps to 99,
                Field.StuntmanPenalty to 999, Field.StuntmanLap to 5999990,
            )
        },
        PanelGame.MagnaCarta to listOf(0, 1).flatMap { fights ->
            listOf(1, 3, 11).map { count ->
                val members = IntArray(2 * count) { if (it % 2 == 0) (it / 2 % 13 or (99 shl 8) or (100 shl 16) or (if (it < 6) 1 shl 24 else 0)) else (9999 shl 16 or 9999) }
                frame(
                    Field.InFight to fights, Field.Money to 9999999, Field.Members to count, Field.Scene to if (fights == 0 && count > 1) 4721 else 0, Field.MagnaChi to 0x77777777,
                    Field.MagnaLead to 1000, Field.MagnaFoeLead to 1000, Field.MagnaLeadCost to 30, Field.MagnaFoeLeadCost to 500, Field.Nearby to 18,
                ).put(0, *members).put(22, if (fights == 0) "The Great Temple of the " else "").also { v ->
                    if (fights == 1) for (i in 0..2) v.put(28 + 11 * i, 5 or (0x1f shl 4)).put(29 + 11 * i, "Spell of Revival WWW").put(34 + 11 * i, "Ryusei Ikko Kai WWWW")
                }
            }
        },
        PanelGame.GodHand to listOf(
            frame(
                Field.Health to 2000, Field.Capacity to 2000, Field.Tension to 1000, Field.TensionCap to 1000, Field.TensionNeeded to 500, Field.Level to 4,
                Field.Progress to 999, Field.Money to 9999999, Field.Orbs to 6, Field.OrbsCap to 6,
            ),
        ),
        PanelGame.SonsOfLiberty to listOf(0, 1).flatMap { radar ->
            listOf(0, 1, 4).map { phase ->
                frame(
                    Field.Health to 200, Field.Capacity to 200, Field.Radar to radar, Field.Phase to phase, Field.Alarm to 1000, Field.Clip to 30,
                    Field.Magazine to 30, Field.Others to 2 * radar, Field.Breath to 1000, Field.BreathCap to if (phase == 0) 1000 else 0,
                ).put(0, "AKS-74U").put(3, 9999 shl 16 or 9999).put(4, "BODY ARMOR").put(8, "GRIP LV3").put(14, "METAL GEAR")
            }
        },
        PanelGame.Underground2 to listOf(
            frame(
                Field.Speed to 240, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Money to 9999999,
                Field.Nitrous to -1, Field.Scene to 4000, Field.Nearby to 8,
            ).also { v -> for (i in 0 until 8) v.put(2 * i, 0, 0xffffff00.toInt() or i + 3) },
            frame(*nitrous, Field.Shown to 23, Field.Scene to 4000, Field.Board to 6).also { v ->
                for (i in 0 until 6) v.put(28 + 6 * i, "Kristian Westwood").put(32 + 6 * i, 123456, i and 1)
            },
            frame(*nitrous, Field.Shown to 5),
        ),
        PanelGame.MostWanted to listOf(
            frame(*nitrous, Field.Shown to 0, Field.Money to -1, Field.Scene to 4000, *chase),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 4000, Field.Board to 4, Field.Heat to 5900).also { v ->
                for (i in 0 until 4) v.put(28 + 6 * i, "VERSHININ").put(32 + 6 * i, 9999, i and 1)
            },
        ).onEach { v -> for (i in 0 until 4) v.put(52 + 3 * i, i, 99999, 240000) },
        PanelGame.Persona4 to listOf(
            frame(Field.PersonaPlace to 1, Field.Weather to 2, Field.Day to (30 or 512)).put(35, 0x54321, *IntArray(11) { 0x0141_0141 }),
            frame(Field.PersonaPlace to 1, Field.Weather to -1, Field.Day to -1),
            frame(Field.PersonaPlace to 2, Field.Mapped to 5, Field.East to 325, Field.North to -250, Field.Day to 364)
                .put(35, *IntArray(12) { -1 }).put(47, 0x00d1_0001),
            *Array(9) { count ->
                frame(Field.PersonaPlace to 3, Field.Nearby to count, Field.Selected to count % 5 - 1, Field.Day to 30).also { v ->
                    for (i in 0 until count) v.put(35 + 3 * i, 99 shl 9 or 5, 0x1ac688, 0x100021)
                }
            },
        ).onEach { v ->
            for ((field, value) in listOf(Field.Money to 9999999, Field.Members to 4, Field.TimeOfDay to 4, Field.PersonaLevel to 99, Field.Missing to 99999))
                v.values[field.ordinal] = value
            for (i in 0 until 4) v.put(3 * i, 999 shl 16 or 999, 999 shl 16 or 999, (i + 1 shl 21) or (99 shl 25) or if (i == 2) 0x100040 else 0)
            v.put(16, *IntArray(12) { 99 shl 9 or it + 1 }).put(28, "Shopping District, North")
        },
        // With fewer than three the page has empty places for the others, which this test does not see.
        PanelGame.DigitalDevilSaga2 to listOf(3, 5).flatMap { party ->
            listOf(
                frame(Field.SagaPlace to 1, Field.Members to party), frame(Field.SagaPlace to 2, Field.Members to party, Field.Mapped to 5, Field.Scene to 26),
                frame(Field.SagaPlace to 3, Field.Members to party, Field.Selected to party - 1), frame(Field.SagaPlace to 3, Field.Members to party, Field.Selected to -1),
            )
        }.onEach { v ->
            v.values[Field.Money.ordinal] = 9999999
            v.values[Field.SolarNoise.ordinal] = 5
            for (i in 0 until v[Field.Members])
                v.put(6 * i, 999 shl 16 or 999, 999 shl 16 or 999, i + 1 or (i + 1 shl 16) or (99 shl 20) or (if (i < 3) 1 shl 28 else 0), 999999, 1, 200000)
            v.put(30, "Administrative District").put(36, "4th Layer 7F")
        },
        PanelGame.Underground to listOf(
            frame(*nitrous, Field.Shown to 23, Field.Scene to 1003, Field.Nearby to 7, Field.Board to 6),
            frame(*nitrous, Field.Shown to 35, Field.Scene to 1301, Field.Nearby to 1, Field.Board to 6, Field.Score to 99999999),
            frame(*nitrous, Field.Shown to 22, Field.Laps to 0, Field.Lap to 99, Field.Scene to 1003),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1003),
            frame(*nitrous, Field.Shown to 7),
        ).onEach { v ->
            v.put(RoadSign.COURSE_AT, "A course with a long name 12")
            for (i in 0 until 6) v.put(28 + 6 * i, "Player 12345").put(32 + 6 * i, if (i == 3) 599999 else -599999, i / 5)
        },
        PanelGame.Carbon to listOf(
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Nearby to 7, Field.Board to 6, Field.Crew to 1000, Field.Wingman to 1),
            frame(*nitrous, Field.Shown to 69, Field.Scene to 1, Field.Board to 4, Field.Gate to 10, Field.Gates to 12),
            frame(*nitrous, Field.Shown to 33, Field.Scene to 12, Field.Board to 4, Field.Score to 99999999, Field.Covered to 100),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Board to 6, *chase, Field.Money to -1),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1, Field.Money to 999999999, Field.Heat to 10000, Field.Covered to -1),
        ).onEach { v ->
            val beside = if (v[Field.Shown] > 7) 99999 else 59999
            for (i in 0 until v[Field.Board]) v.put(28 + 6 * i, "Player 123").put(32 + 6 * i, if (i == 3 || v[Field.Shown] > 7) beside else -beside, i % 3)
        },
        PanelGame.Undercover to listOf(
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Nearby to 7, Field.Money to -1, Field.Covered to -1),
            frame(*nitrous, Field.Shown to 5, Field.Scene to 1, Field.Gate to 10, Field.Gates to 12, Field.Money to 99999999),
            frame(*nitrous, Field.Shown to 5, Field.Scene to 1, Field.Covered to 100, *chase, Field.Money to 99999999),
            frame(*nitrous, Field.Shown to 7, Field.Scene to 1, Field.Laps to 0, Field.Lap to 99, Field.Driven to 999999, Field.Money to -1),
            frame(*nitrous, Field.Shown to 0, Field.Scene to 1, Field.Heat to 10000, Field.Covered to -1, Field.Money to -1),
        ).onEach { v ->
            v.values[Field.Factor.ordinal] = 20
            v.values[Field.ExperienceCap.ordinal] = 1000
        },
        PanelGame.Okami to listOf(
            arrayOf(Field.Scene to 3, Field.Powers to 0x7fff, Field.Goals to 5, Field.Nearby to 9, Field.Chapter to 31),
            arrayOf(Field.Scene to 21, Field.Powers to 0x1ff, Field.Goals to 2, Field.RoomsShown to 1, Field.Room to 3),
            arrayOf(Field.Powers to 0x70, Field.Goals to 1),
            arrayOf(Field.Indoors to 1),
        ).map { place ->
            frame(
                Field.Health to 6000, Field.Capacity to 6000, Field.Magic to 0x3c00 * 20, Field.MagicCap to 0x3c00 * 20, Field.Stamina to 2000,
                Field.StaminaCap to 2000, Field.Money to 99999999, Field.Experience to 9999, Field.Special to 9999, Field.Orbs to 100, Field.OrbsCap to 100,
                Field.Held to 15, Field.Equipped to 12, Field.Weapons to 0xcd9d0b, *place,
            ).put(18, 0, 7, 90, 45, 2)
        },
        PanelGame.ValkyrieProfile2 to listOf(
            frame(Field.ValkyriePlace to 1, Field.Members to 1),
            frame(Field.ValkyriePlace to 1, Field.Members to 4),
            frame(Field.ValkyriePlace to 2, Field.Members to 4, Field.Mapped to 5, Field.Treasures to 100, Field.Explored to 100).put(16, *IntArray(6) { 0x01010101 }),
            *Array(9) { count ->
                frame(
                    Field.ValkyriePlace to 3, Field.Members to 4, Field.ActionPoints to 100, Field.HeatLeft to 100, Field.Leading to count % 5 - 1, Field.Nearby to count,
                    Field.Selected to count - 1,
                ).put(30, *IntArray(count * 4) { 1000 shl 16 })
            },
        ).onEach { v ->
            for ((field, value) in listOf(Field.Money to 99999999, Field.Crystals to 99999)) v.values[field.ordinal] = value
            for (i in 0 until 4) v.put(4 * i, 99999, 99999, 9999999, 1 or (99 shl 8) or (i shl 16) or (0xff shl 24))
        },
        PanelGame.JakX to listOf(
            arrayOf(Field.Event to 1, Field.Shown to 135, Field.Nearby to 6),
            arrayOf(Field.Event to 5, Field.Shown to 772, Field.Nearby to 6),
            arrayOf(Field.Event to 18, Field.Shown to 0, Field.Nearby to 1),
            arrayOf(Field.Event to 8, Field.Shown to 4, Field.Nearby to 1, Field.Aim to 5, Field.Medal to 2, Field.Score to 99999, Field.AimCount to 99999),
            arrayOf(Field.Event to 2, Field.Shown to 38, Field.Nearby to 2, Field.Aim to 1, Field.AimCount to 99999),
            arrayOf(Field.Event to 3, Field.Shown to 6, Field.Nearby to 1, Field.Aim to 2, Field.AimCount to 5999, Field.Medal to 1),
            arrayOf(Field.Event to 11, Field.Shown to 1060, Field.Nearby to 1, Field.Aim to 4, Field.AimCount to 999, Field.Lap to 99, Field.Laps to 0),
        ).map { event ->
            frame(
                Field.Rank to 6, Field.Cars to 6, Field.Lap to 99, Field.Laps to 99, Field.LapTime to 5999999, Field.Score to 9999999, Field.Health to 1000,
                Field.Boost to 1000, Field.DarkEco to 1000, Field.Held to 3, Field.Clip to 99, Field.Equipped to 13, Field.Reserve to 99, *event,
            ).also { v ->
                for (i in 0 until v[Field.Nearby]) v.put(6 * i, -1, i + 1 or (if (i == 5) 0x400 else 0), 99999, 0x57575757, 0x57575757, 0x57575757)
            }
        },
        PanelGame.MidnightClub3 to listOf(
            arrayOf(Field.Money to 99999999, Field.Style to 2, Field.Special to 5),
            arrayOf(Field.Money to 99999999, Field.Chase to 1, Field.Police to 12, Field.Nearby to 7),
            arrayOf(Field.Event to 4, Field.Shown to 5, Field.Gate to 10, Field.Gates to 32, Field.Board to 6),
            arrayOf(Field.Event to 7, Field.Shown to 7, Field.Lap to 9, Field.Laps to 9, Field.Board to 6, Field.Nearby to 7),
            arrayOf(Field.Event to 7, Field.Shown to 7, Field.Lap to 1, Field.Laps to 2, Field.Board to 3, Field.Chase to 1, Field.Police to 3),
            arrayOf(Field.Event to 18, Field.Shown to 4, Field.Gate to 10, Field.Gates to 32, Field.TimeLeft to 12340),
            arrayOf(Field.Event to 21, Field.Shown to 6, Field.Lap to 1, Field.Laps to 5, Field.Scene to 0, Field.GoldTime to 599990),
        ).map { event ->
            frame(
                Field.Speed to 288, Field.Dial to 200, Field.Miles to 1, Field.Gear to 6, Field.Revs to 9999, Field.RedLine to 8000, Field.DialEnd to 9000,
                Field.Condition to 0, Field.Magazine to 5, Field.Clip to 3, Field.Boost to 1000, Field.Rank to 6, Field.Cars to 6, Field.LapTime to 3599999,
                Field.LastLap to 3599999, Field.TimeLeft to -1, Field.Money to -1, Field.Scene to 1, Field.Event to 1, *event,
            ).also { v -> for (i in 0 until v[Field.Board]) v.put(28 + 6 * i, "Player 123456789").put(32 + 6 * i, Int.MIN_VALUE, i / 3 % 2) }
        },
        PanelGame.WipeoutFusion to listOf(
            arrayOf(Field.Event to 4),
            arrayOf(Field.Event to 4, Field.Lap to 0),
            arrayOf(Field.Event to 2, Field.Shown to 20, Field.LapRecord to 599999, Field.GoldTime to 100000),
            arrayOf(Field.Event to 9, Field.Shown to 2, Field.Level to 99, Field.Score to 99999999, Field.Factor to 16, Field.TimeLeft to 9999),
            *Array(6) {
                val time = it == 1 || it == 5
                arrayOf(Field.Event to 3, Field.Aim to it + 1, Field.AimCount to if (time) 100000 else 5, Field.Eliminated to 15, Field.Shown to if (time) 20 else if (it == 2) 22 else 23)
            },
        ).map { event ->
            frame(
                Field.Speed to 1149, Field.DialEnd to 1149, Field.Health to 100, Field.Capacity to 100, Field.Shown to 23, Field.Rank to 16, Field.Cars to 16,
                Field.Lap to 5, Field.Laps to 5, Field.LapTime to 599999, Field.LastLap to 599999, Field.BestLap to 599999, Field.Scene to 1, Field.Nearby to 1,
                Field.Pilot to 7, Field.Held to 5, Field.Clip to 99, *event,
            ).put(48, 599999, 599999, 599999)
        },
        PanelGame.OutRun2006 to listOf(
            arrayOf(Field.Event to 1, Field.Score to 99999999, Field.Laps to 15),
            arrayOf(Field.Event to 2, Field.Score to -1, Field.Orbs to 9999, Field.Pilot to 1, Field.Laps to 15),
            arrayOf(Field.Event to 6, Field.Score to -1, Field.Laps to 6, Field.Covered to 0, Field.Foe to 1000, Field.Aim to 1),
            arrayOf(Field.Event to 6, Field.Score to 9999999, Field.AimCount to 9999999, Field.Laps to 6, Field.Covered to 1000, Field.Foe to 1000, Field.Aim to 2),
            arrayOf(Field.Event to 5, Field.Score to -1, Field.Orbs to 9999, Field.Pilot to 0, Field.Laps to 0, Field.Scene to 0),
            arrayOf(Field.Event to 7, Field.Score to -1, Field.Laps to 15),
        ).map { drive ->
            frame(
                Field.AimCount to -1, Field.Aim to -1, Field.Orbs to -1, Field.Pilot to -1, Field.Covered to -1, Field.Foe to -1, Field.Speed to 388,
                Field.Gear to 6, Field.DialEnd to 6, Field.Revs to 10000, Field.TimeLeft to 160, Field.LapTime to 5999999, Field.Rank to 6, Field.Cars to 6,
                Field.Lap to 5, Field.Room to 14, Field.Scene to 1, *drive,
            ).also { v ->
                var i = 0
                for (row in 0 until 5) for (column in 0..row) {
                    v.put(i, (row shl 5) or (column shl 9) or ((if (row < 4) i + row + 1 else 15) shl 13) or ((if (row < 4) i + row + 2 else 15) shl 17))
                    i++
                }
                v.put(15, 0, 0x7fff7fff, -65536, 65535, 0x40004000, -1)
                v.put(21, 9999, 9999, -9999, 9999, 9999)
            }
        },
        PanelGame.FlatOut2 to listOf(
            arrayOf(Field.Event to 0, Field.Lap to 10, Field.Laps to 10),
            arrayOf(Field.Event to 0, Field.Lap to 10, Field.Laps to 10, Field.Scene to 0),
            arrayOf(Field.Event to 3, Field.TimeLeft to 60000),
            arrayOf(Field.Event to 2, Field.Aim to 2, Field.Score to 9999999, Field.Lap to 1, Field.Laps to 10),
            arrayOf(Field.Event to 2, Field.Aim to 9, Field.Score to 9999999, Field.Lap to 10, Field.Laps to 10),
        ).map { event ->
            frame(
                Field.Speed to 388, Field.Gear to 6, Field.Revs to 10000, Field.Nitrous to 1000, Field.Rank to 8, Field.Cars to 8, Field.Scene to 1,
                Field.Dial to 80, *event,
            ).also { v ->
                val results = v.values[Field.Lap.ordinal] > 1 && v.values[Field.Event.ordinal] == 2
                for (i in 0 until 8) {
                    v.put(7 * i, "SOFIA MARTINEZ W")
                    v.put(7 * i + 4, if (results) 9999999 else if (v.values[Field.Event.ordinal] == 2) -1 else i * 0x20002000)
                    v.put(7 * i + 5, if (results) 9999999 else if (v.values[Field.Event.ordinal] == 2) -1 else 0x7f7f7f00 or (i * 14))
                    v.put(7 * i + 6, (if (i == 4) 1 else if (i == 5) 2 else 8) or (i shl 8) or (i shl 12))
                }
            }
        },
        PanelGame.SlyCooper to listOf(2 to 127, 2 to 0, 5 to 127, 6 to 0, 0 to 0).flatMap { (scene, moves) -> listOf(3, 9).map { Triple(scene, moves, it) } }
            .map { (scene, moves, levels) ->
                frame(
                    Field.Scene to scene, Field.Room to 2, Field.Lives to 99, Field.Charms to 2, Field.Money to 99, Field.Bottles to 40,
                    Field.BottlesCap to 40, Field.Progress to 100, Field.Powers to moves, Field.Selected to if (moves == 0) -1 else 5,
                ).also { v ->
                    for (i in 0 until 45) if (i % 9 < levels) v.put(i, 0x1ef or (5990 shl 16))
                    for (i in 0 until 5) v.put(45 + i, 3 or (9 shl 8) or (9 shl 16) or (9 shl 24))
                    // A level with things of its own to count has no clues.
                    if (scene == 5) {
                        v.values[Field.BottlesCap.ordinal] = 0
                        v.put(50, 'N'.code, 48, 50, 'T'.code, 5990, 0, 'z'.code, 80, 4)
                    }
                }
            },
        PanelGame.UltimateAlliance to listOf(0, 1, 8).map { goals ->
            frame(Field.Selected to 3, Field.Members to 4, Field.Money to 99999999, Field.Goals to goals, Field.Nearby to 24).also { v ->
                for (i in 0 until 4) if (goals > 0 || i != 1)
                    v.put(7 * i, 98 or (99 shl 8), (9999 shl 16) or 9999, (9999 shl 16) or 9999, 697965, 999, 100 or (100 shl 8) or (goals shl 16), 0xffffff)
                v.put(28, (199 shl 8) or 3, (199 shl 8) or 1, 3, 3)
                for (i in 0 until goals) v.put(32 + i, 63 or (63 shl 8) or 0x10000)
            }
        },
    ).flatMap { (game, frames) -> frames.map { game to it } }

    /**
     * Draws every page in every height, and fails with all that [check] finds wrong. Without [usual] it leaves out the usual one
     * of two arrangements, which is laid out for 800 units and has smaller captions.
     */
    /** With both units of speed, whatever a test before this one has left. */
    private fun everyPage(usual: Boolean = true, check: (NotingPen) -> List<Any>) {
        val wrong = ArrayList<String>()
        for (unit in 0..1) {
            GamePanel.toggleMiles()
            everyPage(usual, check, wrong)
        }
        assertTrue(wrong.distinct().joinToString("\n"), wrong.isEmpty())
    }

    private fun everyPage(usual: Boolean, check: (NotingPen) -> List<Any>, wrong: MutableList<String>) {
        for ((game, v) in pages + arranged) for (height in HEIGHTS) {
            val pen = NotingPen(height, Pictures(emptyMap(), track = Rect()))
            if (!usual && !pen.high && arranged.any { it.second === v }) continue
            val gauges = game.gauges!!()
            // Some wait a few seconds for their pictures.
            for (now in listOf(1000L, 6000L)) gauges.sample(v, now)
            pen.page(gauges, v)
            check(pen).mapTo(wrong) { "$game in $height: $it" }
        }
    }

    @Test fun everythingIsInsideOfTheVisibleArea() = everyPage { pen ->
        pen.texts.filter { it.left < pen.left || it.right > pen.right || it.top < pen.top || it.bottom > pen.bottom } +
            pen.shapes.filter { it.left < pen.left || it.right > pen.right || it.top < pen.top || it.bottom > pen.bottom }
    }

    @Test fun allOfTheHeightIsUsed() = everyPage(usual = false) { pen ->
        val first = minOf(pen.texts.minOf { it.top }, pen.shapes.minOf { it.top })
        val last = maxOf(pen.texts.maxOf { it.bottom }, pen.shapes.maxOf { it.bottom })
        if (first - pen.top < 70 && pen.bottom - last < 70) emptyList() else listOf("from $first to $last")
    }

    /** On an Ayn Thor 26 units are 1.5 mm. What has a digit is more than a caption. */
    @Test fun aTextIsLargeEnoughToRead() = everyPage(usual = false) { pen ->
        pen.texts.filter { it.size < if (it.text.any(Char::isDigit) && it.text != "N2O") 31.9f else 25.9f }
    }

    /** The games' own letters have no others. */
    @Test fun theDigitsAreTheSameInEveryLanguage() = inOtherLanguages {
        everyPage(usual = false) { pen -> pen.texts.filter { text -> text.text.any { it.isDigit() && it !in '0'..'9' } } }
    }

    @Test fun noTextLiesOnAnother() = everyPage(usual = false) { pen ->
        pen.texts.flatMapIndexed { i, a ->
            // A shadow has the same text.
            pen.texts.drop(i + 1).filter { b ->
                a.text != b.text && a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom
            }.map { "$a and $it" }
        }
    }

    @Test fun aFingerFindsWhatCanBeTapped() = everyPage { pen ->
        pen.places.filter { p ->
            p.right - p.left < 100 || p.bottom - p.top < 100 ||
                p.left < pen.left || p.right > pen.right || p.top < pen.top || p.bottom > pen.bottom ||
                pen.places.any { it !== p && it.left < p.right && p.left < it.right && it.top < p.bottom && p.top < it.bottom }
        }.map { "a tap from ${it.left}, ${it.top} to ${it.right}, ${it.bottom}" }
    }

    // ---- What a tap does, where it is drawn ----

    @Test fun aCityZoomsAndTakesAPinOnItsMapAndChangesTheUnitBesideIt() {
        for (height in HEIGHTS) {
            val gauges = PanelGame.ViceCity.gauges!!()
            val v = frame(*driving)
            val pen = NotingPen(height)
            pen.page(gauges, v)
            assertTrue(pen.has("80 m"))
            assertTrue(pen.tapOn("N"))
            pen.page(gauges, v)
            assertTrue("$height", pen.has("160 m"))
            assertTrue(pen.tapOn("160 m"))
            pen.page(gauges, v)
            assertTrue("$height", pen.has("40 m"))

            assertTrue(pen.tapOn("N", held = true))
            v.values[Field.East.ordinal] = 1230
            pen.page(gauges, v)
            assertTrue("$height: how far it is to the pin", pen.has("123 m"))
            assertTrue(pen.tapOn("N", held = true))
            pen.page(gauges, v)
            assertFalse(pen.has("123 m"))

            val unit = if (pen.has("MPH")) "MPH" else "KM/H"
            assertTrue(pen.tapOn(unit))
            pen.page(gauges, v)
            assertFalse("$height", pen.has(unit))
            v.values[Field.Vehicle.ordinal] = 0
            pen.page(gauges, v)
            assertFalse("no unit on foot", pen.tapOn("ON FOOT"))
        }
    }

    @Test fun residentEvilZoomsOnItsMapOnly() {
        for (height in HEIGHTS) {
            val v = frame(*leon, Field.Room to 3)
            val pen = NotingPen(height)
            pen.page(PanelGame.ResidentEvil4.gauges!!(), v)
            val map = pen.places.single()
            assertTrue("$height", pen.tap(map.left + 5, map.top + 5, false) && pen.tap(map.right - 5, map.bottom - 5, false))
            assertFalse("on the gauges", pen.tapOn("LEON"))
            assertFalse("on the case", pen.tap(1000f, pen.at(400f), false))
            v.values[Field.Room.ordinal] = -1
            pen.page(PanelGame.ResidentEvil4.gauges!!(), v)
            assertFalse("where there is no map", pen.tapOn("NO MAP"))
        }
    }

    // ---- The height ----

    @Test fun aPlaceIsAsFarDownThePageInEveryHeight() {
        for (height in HEIGHTS) {
            val pen = NotingPen(height)
            assertEquals(pen.top, pen.at(0f), 0.01f)
            assertEquals(400f, pen.at(400f), 0.01f)
            assertEquals(pen.bottom, pen.at(800f), 0.01f)
            assertEquals(height / 800, pen.tall, 0.001f)
        }
        assertEquals(30f, NotingPen(800f).grow(30f, 50f), 0.01f)
        assertEquals(50f, NotingPen(1050f).grow(30f, 50f), 0.01f)
    }

    @Test fun aPageStaysInTheMiddleOfAViewThatIsHigher() {
        val pen = NotingPen(2000f)
        assertEquals(1050f, pen.at(800f) - pen.at(0f), 0.01f)
        assertEquals(400f, (pen.at(800f) + pen.at(0f)) / 2, 0.01f)
        assertEquals(50f, pen.grow(30f, 50f), 0.01f)
    }

    @Test fun aHighPageHasAnArrangementOfItsOwn() {
        assertEquals(listOf(30f, 30f, 30f, 50f, 50f), listOf(800f, 896f, 1000f, 1049f, 2000f).map { NotingPen(it).pick(30f, 50f) })
    }

    @Test fun whatIsEnlargedKeepsItsPlace() {
        val pen = NotingPen(800f)
        pen.enlarged(2f, 10f, 20f, 100f, 200f) { pen.box(10f, 20f, 5f, 5f, 0, 0f) }
        val shape = pen.shapes.single()
        assertEquals(listOf(100f, 200f, 110f, 210f), listOf(shape.left, shape.top, shape.right, shape.bottom))
    }

    @Test fun aTapFindsWhatWasDrawnThereLast() {
        val pen = NotingPen(800f)
        val done = ArrayList<String>()
        pen.onTap(100f, 100f, 400f, 400f) { held -> done += if (held) "hold" else "tap" }
        pen.onTap(300f, 300f, 200f, 200f) { done += "on top" }
        assertTrue(pen.tap(100f, 100f, false) && pen.tap(299f, 499f, true) && pen.tap(300f, 300f, false))
        assertFalse("beside it", pen.tap(500f, 300f, false) || pen.tap(300f, 99f, false))
        assertEquals(listOf("tap", "hold", "on top"), done)
    }

    @Test fun aHoldDoesNothingWhereThereAreOnlyTaps() {
        val pen = NotingPen(800f)
        var taps = 0
        pen.onTap(100f, 100f, 400f, 400f, holds = false) { taps++ }
        assertFalse(pen.tap(200f, 200f, true))
        assertTrue(pen.tap(200f, 200f, false))
        assertEquals(1, taps)
    }

    private companion object {
        val HEIGHTS = listOf(800f, 896f, 1049f)
        val CITIES = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)
    }
}
