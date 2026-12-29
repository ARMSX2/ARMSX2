// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import androidx.annotation.Keep
import java.util.Locale

/** The games that have a panel, and what draws it: GamePanels::Game (pcsx2/GamePanels/GamePanels.h), in its order. */
internal enum class PanelGame(val gauges: (() -> GameGauges)?) {
    None(null),
    LibertyCity({ CityGauges(LibertyCity) }),
    ViceCity({ CityGauges(ViceCity) }),
    SanAndreas({ CityGauges(SanAndreas) }),
    SanAndreas3({ CityGauges(SanAndreas3) }),
    LibertyStories({ CityGauges(LibertyStories) }),
    GodOfWar2(::GodOfWarGauges),
    SnakeEater({ SnakeEaterGauges(64) }),
    ArmoredCore3(::ArmoredCoreGauges),
    Katamari(::KatamariGauges),
    Burnout3(::BurnoutGauges),
    GranTurismo4(::GranTurismoGauges),
    Colossus(::ColossusGauges),
    RatchetClank3(::RatchetGauges),
    SpiderMan3(::SpiderManGauges),
    RogueGalaxy(::RogueGalaxyGauges),
    DragonQuest8(::DragonQuestGauges),
    GodOfWar(::GodOfWar1Gauges),
    ResidentEvil4(::ResidentEvilGauges),
    GodHand(::GodHandGauges),
    Black(::BlackGauges),
    FinalFantasyX(::FantasyGauges),
    AceCombat5(::AceCombatGauges),
    SonsOfLiberty({ SonsOfLibertyGauges(17671f) }),
    Substance({ SonsOfLibertyGauges(17671f) }),
    Scarface(::ScarfaceGauges),
    Underground2({ NeedForSpeedGauges(Underground2) }),
    MostWanted({ NeedForSpeedGauges(MostWanted) }),
    ShaolinMonks(::ShaolinMonksGauges),
    DevilMayCry3(::DevilMayCryGauges),
    Sly3(::SlyGauges),
    Jak2({ JakGauges(third = false) }),
    Jak3({ JakGauges(third = true) }),
    WipeoutFusion(::WipeoutGauges),
    DirgeOfCerberus(::DirgeGauges),
    SlyCooper(::ThiefGauges),
    KingdomHearts(::HeartsGauges),
    Persona4(::PersonaGauges),
    ChampionsOfNorrath(::NorrathGauges),
    DarkAlliance({ DarkAllianceGauges(second = false) }),
    DarkAlliance2({ DarkAllianceGauges(second = true) }),
    Underground(::UndergroundGauges),
    Carbon(::CarbonGauges),
    Undercover(::UndercoverGauges),
    UltimateAlliance(::AllianceGauges),
    ModernCombat(::CombatGauges),
    CallOfDuty3(::DutyGauges),
    Okami(::OkamiGauges),
    ValkyrieProfile2(::ValkyrieGauges),
    TalesOfTheAbyss(::AbyssGauges),
    JakX(::JakXGauges),
    DevilMayCry(::DanteGauges),
    DevilMayCry2(::HunterGauges),
    MidnightClub3(::MidnightClubGauges),
    MidnightClub3Later(::MidnightClubGauges),
    FlatOut2(::FlatOutGauges),
    OutRun2006(::OutRunGauges),
    DigitalDevilSaga2(::DevilSagaGauges),
    Driver3(::DriverGauges),
    TrueCrime(::TrueCrimeGauges),
    Onimusha3(::SamuraiGauges),
    OnimushaDawn(::DawnGauges),
    Godfather(::GodfatherGauges),
    BeyondGoodAndEvil(::BeyondGoodAndEvilGauges),
    FatalFrame3(::TormentedGauges),
    Xenosaga(::XenosagaGauges),
    Stuntman(::StuntmanGauges),
    MagnaCarta(::MagnaGauges),
    SpiderMan2(::SpiderMan2Gauges),
    UltimateSpiderMan(::UltimateSpiderManGauges),
    HalfLife(::HalfLifeGauges),
    LegoBatman(::LegoBatmanGauges),
    CrashTwinsanity(::CrashTwinsanityGauges),
    SinTzu(::SinTzuGauges),
    ReturnOfTheKing(::ReturnOfTheKingGauges),
    RatchetClank(::RatchetClankGauges),
    KingdomHearts2(::KingdomHearts2Gauges),
    DownhillDomination(::DownhillDominationGauges),
    DevilMayCry3Special(::DevilMayCryGauges),
    Drakengard(::DrakengardGauges),
    SamuraiChamploo(::SamuraiChamplooGauges),
    BatmanBegins(::BatmanBeginsGauges),
    SonicHeroes(::SonicHeroesGauges),
    SonicUnleashed(::SonicUnleashedGauges),
    SonicRiders(::SonicRidersGauges),
    SpiderMan2002(::SpiderMan2002Gauges),
    EverybodysGolf4({ EverybodysGolf4Gauges() }),
    ApeEscape2(::ApeEscape2Gauges),
    Manhunt2(::Manhunt2Gauges),
    Sopranos(::SopranosGauges),
    MostWantedBlack({ NeedForSpeedGauges(MostWantedBlack) }),
    HotShotsGolfFore({ EverybodysGolf4Gauges(us = true) }),
    FinalFantasyXInternational(::FantasyGauges),
    FinalFantasyXEarlier(::FantasyGauges),
    GodOfWar2Europe(::GodOfWarGauges),
    GodOfWarEurope(::GodOfWar1Gauges),
    ResidentEvil4Europe(::ResidentEvilGauges),
    SanAndreasEurope({ CityGauges(SanAndreas) }),
    SanAndreasEurope2({ CityGauges(SanAndreas3) }),
    ViceCityEarlier({ CityGauges(ViceCity) }),
    ViceCityEurope({ CityGauges(ViceCity) }),
    Underground2Europe({ NeedForSpeedGauges(Underground2Europe) }),
    MostWantedEurope({ NeedForSpeedGauges(MostWantedEurope) }),
    MostWantedEurope2({ NeedForSpeedGauges(MostWantedEurope2) }),
    CarbonCollectors(::CarbonGauges),
    CarbonEurope(::CarbonGauges),
    CarbonEuropeCollectors(::CarbonGauges),
    CarbonRussian(::CarbonGauges),
    MidnightClub3Remix(::MidnightClubGauges),
    MidnightClub3RemixEurope(::MidnightClubGauges),
    BlackEurope(::BlackGauges),
    ShaolinMonksEurope(::ShaolinMonksGauges),
    Manhunt2Europe(::Manhunt2Gauges),
    ProjectZero3(::TormentedGauges),
    SlyRaccoon(::ThiefGauges),
    Sly3Europe(::SlyGauges),
    HalfLifeEurope(::HalfLifeGauges),
    SpiderMan2Europe(::SpiderMan2Gauges),
    GodfatherEurope(::GodfatherGauges),
    SnakeEaterOriginal({ SnakeEaterGauges(0) }),
    SnakeEaterEurope({ SnakeEaterGauges(0) }),
    DownhillDominationEurope(::DownhillDominationGauges),
    ModernCombatEurope(::CombatGauges),
    SonicUnleashedEurope(::SonicUnleashedGauges),
    CallOfDuty3Europe(::DutyGauges),
    ChampionsOfNorrathEurope(::NorrathGauges),
    ChampionsOfNorrathSpain(::NorrathGauges),
    ValkyrieProfile2Japan({ ValkyrieGauges(japanese = true) }),
    CrashTwinsanityEurope(::CrashTwinsanityGauges),
    Burnout3Europe(::BurnoutGauges),
    GodHandEurope(::GodHandGauges),
    ScarfaceEurope(::ScarfaceGauges),
    GranTurismo4Europe(::GranTurismoGauges),
    Jak3Europe({ JakGauges(third = true) }),
    DevilMayCry3Europe(::DevilMayCryGauges),
    DevilMayCry3SpecialEurope(::DevilMayCryGauges),
    SonsOfLibertyEurope({ SonsOfLibertyGauges(20000f) }),
    Tenkaichi3(::TenkaichiGauges),
    Tenkaichi3Europe(::TenkaichiGauges),
    SparkingMeteor(::TenkaichiGauges),
    TekkenTag(::TekkenTagGauges),
    TekkenTagEurope(::TekkenTagGauges),
    TekkenTagJapan(::TekkenTagGauges),
    PaRappa2(::PaRappaGauges),
    PaRappa2Europe(::PaRappaGauges),
    WrathOfCortex(::WrathOfCortexGauges),
    WrathOfCortexRevised(::WrathOfCortexGauges),
    Dokapon(::DokaponGauges),
    Bully(::BullyGauges),
    Nascar(::NascarGauges),
    BurnoutRevenge(::BurnoutRevengeGauges),
    BurnoutRevengeEurope(::BurnoutRevengeGauges),
    Budokai3(::BudokaiGauges),
    SmackDown(::SmackDownGauges),
    SmackDownEurope(::SmackDownGauges),
    FatalFrame(::FatalFrameGauges),
    KungFuPanda(::KungFuPandaGauges),
    GuitarHero(::GuitarHeroGauges),
    JustCause(::JustCauseGauges),
    JustCauseEurope(::JustCauseGauges),
    HotPursuit(::HotPursuitGauges),
    TekkenFour(::TekkenFourGauges),
    WarriorWithin(::WarriorWithinGauges),
    WarriorWithinEurope(::WarriorWithinGauges),
    Fifa14(::FifaGauges),
    Ultraman(::UltramanGauges),
}

/** The items of a game's own display that gauges can draw in their place: GamePanels::Item, in its order. */
internal enum class Item {
    Map, Speed, Rank, Lap, Times, Health, Stamina, Weapon, Foe, Money, Adrenaline, HeroPoints, Wanted, Clock,
    Ammunition, Heat, Energy, Magic, Rage, Size, Goal, Camouflage, Party, Compass, Turns, Altitude, Score, Style, Crew, Other,
}

/** The values of a [GamePanelFrame]: GamePanels::Field, in its order. */
internal enum class Field {
    Id, Valid, Generation, Health, Capacity, Armour, Money, Wanted, Hour, Minute, Vehicle, Speed, Condition, East,
    North, Facing, Clip, Reserve, Magic, MagicCap, Rage, Eyes, Feathers, Stamina, StaminaCap, Camo, Uniform, Face, Heat,
    Energy, Charging, Selected, Weapons, Diameter, StartDiameter, GoalDiameter, Nearby, Scene, Miles, Gear, Revs, RedLine,
    DialEnd, Rank, Cars, Lap, Laps, LapTime, LastLap, BestLap, Shown, Throttle, Brake, Turbo, Boost, Fuel, Tank, Halted,
    GoldTime, SilverTime, BronzeTime, Foe, FoeHealth, FoeCapacity, Beaten, HorseAway, Experience, ExperienceCap, Unexplored,
    Healing, Adrenaline, HeroPoints, Progress, Indoors, InFight, Members, Foes, Bank, Night,
    Room, Height, Spell, Keys, Trident, PartnerHealth, PartnerCapacity, Magazine, CaseColumns, CaseRows, RoomsShown, RoomsEntered,
    RoomsSealed, Destination, Merchants, Dial, Radar, Held, Level, Tension, TensionCap, TensionNeeded, Unleashed, Orbs,
    OrbsCap, FirstAid, Grenades, PrimaryDone, SecondaryDone, SecondaryAll, SecondaryWanted, Turned, Special, Altitude,
    Score, TimeLeft, Arcade, Downed, Targets, Order, Warnings, Reach, MapSide, MapEast, MapNorth, Jammed, Rings, Equipped,
    Breath, BreathCap, Others, Phase, Alarm, Doors, Weak, Balls, Raging, CopHeat, GangHeat, Seen, Circles, Drugs, Nitrous,
    Covered, Board, Route, SlowMotion, Chase, ChaseTime, Police, Wrecked, Damaged, Backup, Caught, Hidden, Cost, Bounty,
    Milestones, Gate, Gates, Crew, Wingman, Driven, Painted, Secrets, SecretsCap, Style, StyleLevel, Triggered, Controls,
    Moves, StyleMoves, Thief, GadgetL1, GadgetL2, GadgetR2, Goals, Gems, DarkEco, LightEco, Guns, Powers, Changed, Event,
    Pilot, LapRecord, Factor, Aim, Medal, AimCount, Eliminated, StoryStep, Materia, MateriaLevel, Ailments, Chain, Chosen,
    BagRows, Bagged, BagCap, Killchains, Accuracy, Criticals, Tasks, Chapter, Lives, Charms, Bottles, BottlesCap,
    PersonaPlace, Day, TimeOfDay, Weather, PersonaLevel, Missing, Mapped, HealthPotions, ManaPotions, Burden, BurdenCap,
    Learning, View, Uncovered, Area, Quests, Words, Kit, Pose, Seats, Played, Effort, ValkyriePlace, Crystals, Outfit,
    Treasures, Explored, ActionPoints, HeatLeft, Leading, AbyssPlace, AbyssDiary, Storey, Tally, InMenu, SagaPlace,
    SolarNoise, TurnIcons, DriverMeters, DriverFirst, DriverSecond, TrueCrimeLeft, TrueCrimeLeftClip, TrueCrimeLeftRoom,
    TrueCrimeStance, TrueCrimeSides, TrueCrimeGood, TrueCrimeBad, TrueCrimeSouth, TrueCrimeNorth, TormentedLenses,
    TormentedOrbs, TormentedSpirit, TormentedCandle, TormentedFlash, TormentedStone, StuntmanStunts, StuntmanNeeded,
    StuntmanSign, StuntmanPenalty, StuntmanLap, MagnaTurn, MagnaChi, MagnaLead, MagnaLeadCost, MagnaFoeLead,
    MagnaFoeLeadCost, Partner, ColossusCharge, ColossusStab, ColossusFlash, Points,
}

/** One sample of a game's own gauges. */
internal class GamePanelFrame {
    val values = IntArray(Field.Points.ordinal + POINT_COUNT + CROWD_COUNT)

    operator fun get(field: Field): Int = values[field.ordinal]

    /** The offset of one of the [Field.Nearby] positions around the player. */
    fun pointX(index: Int): Int = values[Field.Points.ordinal + index] shr 16
    fun pointY(index: Int): Int = values[Field.Points.ordinal + index].toShort().toInt()

    /** The text in [size] of the values from [index] on, four characters to a value with the first lowest, up to a 0. */
    fun text(index: Int, size: Int): String = String(
        CharArray(size * 4) { (values[Field.Points.ordinal + index + it / 4] ushr it % 4 * 8 and 0xff).toChar() },
    ).substringBefore('\u0000')

    /** The same for a text in UTF-8. */
    fun utf8(index: Int, size: Int): String = String(
        ByteArray(size * 4) { (values[Field.Points.ordinal + index + it / 4] ushr it % 4 * 8).toByte() }, Charsets.UTF_8,
    ).substringBefore('\u0000')

    companion object {
        const val POINT_COUNT = 64

        /** The soldiers of Drakengard and the marks on Manhunt 2's radar, after the points: GamePanels::Crowd. */
        const val CROWD_COUNT = 384
    }
}

/** What a marker without an icon looks like: GamePanels::MarkerForm, in its order. */
internal enum class MarkerForm { Square, Above, Below }

/** One of the [Field.Nearby] markers of a city's radar, which its reader keeps in place of the positions. */
internal class Marker(v: GamePanelFrame, index: Int) {
    private val look = v.values[Field.Points.ordinal + index * SIZE + 1]

    /** Its place on the map, in decimetres. */
    val east = v.pointX(index * SIZE)
    val north = v.pointY(index * SIZE)
    val color = look ushr 8 or (255 shl 24)

    /** Whether it shows only while it is on the map. The others wait on the rim, in their direction. */
    val near = look and NEAR != 0

    val hasIcon = look and PLAIN == 0

    /** The number of the game's icon. */
    val icon get() = look and 0x3f

    /** The size, in the game's own unit, and the form of a marker without an icon. */
    val size get() = look shr 2 and 15
    val form get() = MarkerForm.entries[look and 3]

    companion object {
        const val SIZE = 2
        const val NEAR = 0x80
        const val PLAIN = 0x40
    }
}

/** Where an armored core carries a weapon: GamePanels::Mount, in its order, named as in the game's cockpit. */
internal enum class Mount(val label: String) {
    RightArm("ARM UNIT R"), LeftBack("BACK UNIT L"), RightBack("BACK UNIT R"), Inside("INSIDE"), BothBacks("BACK UNIT"),
    LeftArm("ARM UNIT L"), BothArms("ARM UNIT"),
}

/** One of the [Field.Weapons] of Armored Core 3, which its reader keeps in place of the positions. */
internal class Weapon(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE
    val left = v.values[at] ushr 16

    /** 0 for a weapon that needs no rounds. */
    val most = v.values[at] and 0xffff
    val mount = Mount.entries[v.values[at + 1]]
    val kind = String(CharArray(16) { (v.values[at + 2 + it / 4] ushr it % 4 * 8 and 0xff).toChar() }).trimEnd()
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 6
    }
}

/** What a mark on the radar of Armored Core 3 stands for: GamePanels::RadarMark, in its order. */
internal enum class RadarMark { Foe, Missile, Friend }

/**
 * The radar of Armored Core 3, which its reader keeps after the weapons. Places are in thousandths of the radar's range from
 * the player.
 */
internal class RadarReading(private val v: GamePanelFrame) {
    private val at = v[Field.Weapons] * Weapon.SIZE

    /** The sides of the two borders around the mission's area, the inner one first: two to the east of him and two to the north. */
    val borders = List(2) { i -> with(v) { intArrayOf(pointX(at + 2 * i), pointY(at + 2 * i), pointX(at + 2 * i + 1), pointY(at + 2 * i + 1)) } }

    /** Ahead of the player is up, as on the game's own radar. */
    inner class Mark(index: Int) {
        private val bits = v.values[Field.Points.ordinal + at + BORDERS + index]
        val right = bits shr 21
        val ahead = bits shl 11 shr 21
        val kind = RadarMark.entries[bits ushr 8 and 3]

        /** From -1, far above the player, to 1, far below. */
        val lower = bits.toByte().toFloat() / LOWEST
    }

    val marks = List(v[Field.Nearby]) { Mark(it) }

    companion object {
        const val BORDERS = 4
        const val LOWEST = 127
    }
}

/** One of the [Field.Weapons] of Ratchet & Clank, which its reader keeps in place of the positions. */
internal class Gun(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE
    val left = v.values[at] ushr 16

    /** 0 for a weapon that needs no rounds. */
    val most = v.values[at] and 0xffff

    /** Its number in the game. */
    val number = v.values[at + 1] ushr 16

    /** The first is 1. */
    val version = v.values[at + 1] ushr 8 and 0xff

    /** How far it is to the next version in percent, or 100 at the last. */
    val progress = v.values[at + 1] and 0xff
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 2
    }
}

/** What can be wrong with a character of Dragon Quest VIII: GamePanels::Ailment, in its order, and the game's words for it. */
internal enum class Ailment { Paralysed, Asleep, Confused, Envenomated, Poisoned, Dazzled, Fizzled, Cursed }

/** One of the [Field.Members] of the party in Dragon Quest VIII, which its reader keeps in place of the positions. */
internal class Member(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE
    private val more = v.values[at + 6]
    val name = v.text(index * SIZE, 3)
    val health = v.pointX(index * SIZE + 3)
    val mostHealth = v.pointY(index * SIZE + 3)
    val magic = v.pointX(index * SIZE + 4)
    val mostMagic = v.pointY(index * SIZE + 4)

    /** The experience that is missing for the next level, or 0 at the last. */
    val toNext = v.values[at + 5]
    val level = more and 0xff

    /** What tension adds, as the game says it: 0, 5, 20, 50 or 100. */
    val tension = TENSION[more ushr 8 and 0xff]
    val ailments = Ailment.entries.filter { more ushr 16 + it.ordinal and 1 != 0 }

    companion object {
        const val SIZE = 7
        val TENSION = intArrayOf(0, 5, 20, 50, 100)
    }
}

/** One of the kinds of [Field.Foes] in a fight of Dragon Quest VIII, after the characters. */
internal class FoeKind(v: GamePanelFrame, index: Int) {
    val name = v.text(AT + index * SIZE, 6)
    val count = v.values[Field.Points.ordinal + AT + index * SIZE + 6]

    companion object {
        const val AT = 28
        const val SIZE = 7

        /** The name of the place is there instead while there is no fight. It takes this many values. */
        const val PLACE_SIZE = 13
    }
}

/** One of the [Field.Weapons] of the first God of War, which its reader keeps in place of the positions. */
internal class Relic(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE

    /** The first is 1, and 0 stands for one the player does not have. */
    val level = v.values[at]

    /** The red orbs still missing for the next level. */
    val missing = v.values[at + 1]

    /** What the next level costs altogether, or 0 at the last. */
    val cost = v.values[at + 2]
    val inHand = v[Field.Selected] == index || v[Field.Spell] == index

    companion object {
        const val SIZE = 3
    }
}

/** One of the [Field.Weapons] items in the attaché case of Resident Evil 4, which its reader keeps in place of the positions. */
internal class CaseItem(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + index]

    /** Its number in the game. */
    val number = bits and 0xff

    /** How many there are, or the rounds in a weapon. */
    val count = bits ushr 8 and 0x3ff

    /** Its upper left square in the case. */
    val column = bits ushr 18 and 15
    val row = bits ushr 22 and 7

    /** Quarters of a turn clockwise. */
    val quarters = bits ushr 25 and 3

    /** Whether its left and right were changed before that. */
    val mirrored = bits ushr 27 and 1 != 0
    val inHand = v[Field.Selected] == index
}

/** One of the [Field.Nearby] marks on the radar of God Hand, which its reader keeps after the moves. */
internal class HandMark(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + AT + index]

    /** How far it is to the right of the player and ahead of him, where 1 is as far as the radar goes. */
    val right = (bits shr 21) / 1000f
    val ahead = (bits shl 11 shr 21) / 1000f

    /** How strongly the game draws it, at most [FULL]: less for one much higher up or lower down. */
    val strength = bits ushr 4 and 63

    /** The game's number for its picture. From [RIM] on it is farther away than the radar goes, and only its direction counts. */
    val kind = bits and 15

    companion object {
        const val AT = 21
        const val STAR = 1
        const val RIM = 8
        const val FULL = 63
    }
}

/** One of the [Field.Weapons] he carries in Black, which its reader keeps in place of the positions. */
internal class BlackWeapon(v: GamePanelFrame, index: Int) {
    private val at = Field.Points.ordinal + index * SIZE

    /** The rounds in it, and at most. */
    val loaded = v.values[at] ushr 16
    val magazine = v.values[at] and 0xffff

    /** The rounds he carries for it. */
    val spare = v.values[at + 1] ushr 16

    val hasSuppressor = v.values[at + 1] and 2 != 0
    val suppressed = v.values[at + 1] and 4 != 0

    /** What the picture of its kind is called. */
    val picture = "weapon${v.values[at + 1] ushr 8 and 0xff}"
    val name = v.utf8(index * SIZE + 2, SIZE - 2).uppercase(Locale.ROOT).ifEmpty { "WEAPON" }
    val inHand = v[Field.Selected] == index

    companion object {
        const val SIZE = 7
    }
}

/** What a mark on the radar of Ace Combat 5 stands for: GamePanels::SkyMark, in its order. */
internal enum class SkyMark { Foe, HurtFoe, BrokenFoe, Friend, Wingman, Frame, Missile, Beyond }

/** What the wingmen of Ace Combat 5 have been told, in the game's words: GamePanels::WingOrder, in its order. */
internal enum class WingOrder(val label: String) { None(""), Attack("ATTACK"), Cover("COVER"), Disperse("DISPERSE") }

/**
 * What the reader of Ace Combat 5 keeps in place of the positions. Places are in tenths of a pixel of the game's own radar, or
 * of the map it shows instead while the player holds a button, from the middle of either.
 */
internal class SkyReading(private val v: GamePanelFrame) {
    val weapon = v.text(0, 2)

    /** How far each pylon of the chosen weapon is loaded, in percent. */
    val pylons = List(4) { v.values[Field.Points.ordinal + PYLONS] ushr it * 8 and 0xff }.filter { it != NO_PYLON }

    /** The sides of the mission's area: two to the right of the middle and two above it. On the radar these are east and north. */
    val border = with(v) { intArrayOf(pointX(BORDER), pointY(BORDER), pointX(BORDER + 1), pointY(BORDER + 1)) }
    val order = WingOrder.entries[v[Field.Order] and 3]
    val specialWeapons = v[Field.Order] and SPECIAL_WEAPONS != 0

    inner class Mark(index: Int) {
        private val bits = v.values[Field.Points.ordinal + MARKS + index]
        val right = bits shr 21
        val up = bits shl 11 shr 21
        private val sort = SkyMark.entries[bits ushr 7 and 7]
        val beyond = sort == SkyMark.Beyond
        val frame = sort == SkyMark.Frame

        /** Of a frame this is what is in it, and of one that is beyond the radar what waits there. */
        val kind = if (beyond || frame) SkyMark.entries[bits ushr 3 and 7] else sort

        /** Clockwise from up, in degrees. */
        val turn = (bits ushr 3 and 15) * 22.5f
        val onGround = bits and 4 != 0
        val chosen = bits and 2 != 0
        val goal = bits and 1 != 0
    }

    val marks = List(v[Field.Nearby]) { Mark(it) }

    /** What a radar of the foes sees, in whole pixels of the game. On the radar it is [SQUEEZED]. */
    inner class Ring(index: Int) {
        private val bits = v.values[Field.Points.ordinal + MARKS + v[Field.Nearby] + index]
        val right = bits shr 21
        val up = bits shl 11 shr 21
        val radius = bits and 0x3ff
    }

    val rings = List(v[Field.Rings]) { Ring(it) }

    companion object {
        const val PYLONS = 2
        const val NO_PYLON = 0xff
        const val BORDER = 3
        const val MARKS = 5

        /** How much narrower the game's radar draws its rings than high. */
        const val SQUEEZED = 52f / 64
        const val SPECIAL_WEAPONS = 4

        /** The radar's sides, how far it shows ahead and behind, and half a side of the map. */
        const val SIDE = 520
        const val AHEAD = 800
        const val BEHIND = 480
        const val MAP = 870

        /** What [Field.Reach] is long. */
        const val REACH = 760
    }
}

/** The states of alarm in Metal Gear Solid 2: GamePanels::AlertPhase, in its order. */
internal enum class AlertPhase { None, Alert, Evasion, Caution, Jammed }

/** The weapon (0) or the item (1) in use in Metal Gear Solid 2, which its reader keeps in place of the positions. */
internal class InUse(v: GamePanelFrame, index: Int) {
    private val count = v.values[Field.Points.ordinal + index * SIZE + 3]

    /** Empty without one. */
    val name = v.text(index * SIZE, 3)
    val left = count ushr 16

    /** 0 where the game shows no count. */
    val most = count and 0xffff

    companion object {
        const val SIZE = 4
    }
}

/** One of the [Field.Others], the gauges of Metal Gear Solid 2 beside his life, such as his grip or the life of a foe. */
internal class OtherGauge(v: GamePanelFrame, index: Int) {
    private val at = AT + index * SIZE
    val name = v.text(at, 3)

    /** How full it is, in thousandths. */
    val level = v.values[Field.Points.ordinal + at + 3]

    /** The game's colours of its empty and of its full end. */
    val from = v.values[Field.Points.ordinal + at + 4] or OPAQUE
    val to = v.values[Field.Points.ordinal + at + 5] or OPAQUE

    private companion object {
        const val AT = 2 * InUse.SIZE
        const val SIZE = InUse.SIZE + 2
        const val OPAQUE = 0xff shl 24
    }
}

/** What the radar of Metal Gear Solid 2 has on it. Places are in the game's unit, to the right of the player and down. */
internal class SolitonReading(private val v: GamePanelFrame) {
    /** One of the [Field.Nearby] marks. */
    inner class Blip(index: Int) {
        private val place = v.values[AT + index * SIZE]
        private val view = v.values[AT + index * SIZE + 1]
        val x = across(place)
        val y = down(place)

        /** 0 for the player, 1 for one who has noticed nothing, 2 for one who fights, 3 for one who looks for him. */
        val kind = place and 3
        val found = place and 4 != 0
        val always = place and 8 != 0
        val elsewhere = place and 16 != 0
        val heard = place and 32 != 0
        val sees = place and 64 != 0

        /** It is further away, in the direction of its place, which is on the ellipse that just fits into the radar. */
        val away = place and 128 != 0

        /** Where he looks, 4096 for a full turn. 0 is down, and a quarter is to the right. */
        val direction = view and 0xfff

        /** The angle of his field of view, 16 for a full turn, and how far it goes. */
        val angle = view ushr 12 and 63
        val reach = (view ushr 18) * STEP
    }

    /** One of the [Field.Doors], from one end to the other. */
    inner class Door(index: Int) {
        private val at = AT + (v[Field.Nearby] + index) * SIZE
        val x = across(v.values[at])
        val y = down(v.values[at])
        val x2 = across(v.values[at + 1])
        val y2 = down(v.values[at + 1])
        val locked = v.values[at] and 1 != 0
        val elsewhere = v.values[at] and 2 != 0
    }

    val blips = List(v[Field.Nearby]) { Blip(it) }
    val doors = List(v[Field.Doors]) { Door(it) }

    private fun across(bits: Int) = (bits shr 21) * STEP
    private fun down(bits: Int) = (bits shl 11 shr 21) * STEP

    private companion object {
        val AT = Field.Points.ordinal + 26
        const val SIZE = 2
        const val STEP = 10f
    }
}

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
    private val at = Field.Points.ordinal + AT + index * SIZE
    val kind = RoadMilestone.entries[v.values[at] and 31]
    val done = v.values[at] and 0x20 != 0
    val now = v.values[at + 1]
    val goal = v.values[at + 2]

    companion object {
        const val SIZE = 3
        const val AT = 64 - 4 * SIZE
    }
}

/** The values of [Field.Chase]: GamePanels::RoadChase, in its order. */
internal enum class RoadChase { None, On, Cooldown }

/** One of the [Field.Nearby] markers of Need for Speed, which its reader keeps in place of the positions. */
internal class RoadSign(v: GamePanelFrame, private val index: Int) {
    private val values = v.values
    private val look = v.values[Field.Points.ordinal + index * 2 + 1]

    /** Its place, in parts of the map's width from its middle. */
    val east = v.pointX(index * 2)
    val north = v.pointY(index * 2)
    val color = look ushr 8 or (255 shl 24)
    val kind = RoadMark.entries[look and 0x1f]

    /** Whether the game leads the player there, and whether it is a race he has won. */
    val goal = look and 0x40 != 0
    val done = look and 0x20 != 0

    /** Which way it heads, clockwise from the north, or -1. Only for the games that give it: see GamePanels::HEADING_AT. */
    val heading get() = values[Field.Points.ordinal + HEADING_AT + index]

    companion object {
        /** Where a frame with headings has them and, up to the table, the name of the course. */
        const val HEADING_AT = 14
        const val COURSE_AT = 21
        const val COURSE_SIZE = 7

        /** How many parts the map's width has. */
        const val MAP = 51200f

        /** Where the points of the [Field.Route] start among those of the frame. */
        const val ROUTE_AT = 36
    }
}

/** One of the [Field.Board] cars in the table of a race of Need for Speed. */
internal class RoadRacer(v: GamePanelFrame, index: Int) {
    private val at = AT + index * SIZE
    val name = v.text(at, 4)

    /** How far he is behind the player, less than 0 when ahead, or null when the game does not say. In milliseconds or in the game's own unit of length. */
    val gap = v.values[Field.Points.ordinal + at + 4].takeIf { it != Int.MIN_VALUE }
    val own = v.values[Field.Points.ordinal + at + 5] == 1

    /** Whether he drives for the player: GamePanels::BOARD_CREW. */
    val crew = v.values[Field.Points.ordinal + at + 5] == 2

    companion object {
        const val AT = 28
        const val SIZE = 6
    }
}

/** One of the players of Shaolin Monks: GamePanels::MonksFighter, in its order. */
internal class MonksFighter(private val v: GamePanelFrame, private val index: Int) {
    private fun value(at: Int) = v.values[Field.Points.ordinal + index * SIZE + at]

    val who = value(0)
    val name = NAMES[who.coerceIn(0, NAMES.size - 1)]

    /** The level of a kind of special move, by its button. */
    fun level(button: Int): Int = value(1) ushr button * 4 and 15
    fun hasCombo(number: Int): Boolean = value(1) ushr 16 + number and 1 != 0
    fun found(fatality: Int): Boolean = value(2) ushr fatality and 1 != 0
    val energy = value(3)
    val rage = value(4)

    /** How many times [FULL_PART] of [rage] he can have. */
    val parts = value(5).coerceIn(0, 3)
    val experience = value(6)
    val bestCombo = value(7)
    val onMap = value(8) != 0

    /** His place in pixels of the map from its centre. */
    val east = value(9) / 100f
    val north = value(10) / 100f
    val facing = value(11)

    companion object {
        const val SIZE = 12
        const val FULL_PART = 400
        private val NAMES = arrayOf("Liu Kang", "Kung Lao", "Sub-Zero", "Scorpion")
    }
}

/** One of the [Field.Nearby] icons on the map of Shaolin Monks, which its reader keeps after the players. */
internal class MonksMark(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + 2 * MonksFighter.SIZE + index]
    val kind = bits ushr 28
    val east = (bits shl 4 shr 18) / 100f
    val north = (bits shl 18 shr 18) / 100f
}

/** A row of the picture "moves" of Shaolin Monks: GamePanels::MonksMove. */
internal class MonksMove(row: IntArray) {
    val who = row[0] and 15
    val kind = row[0] ushr 4 and 15

    /** For a special move the kind of it, which goes by its button. */
    val button = row[0] ushr 8 and 15

    /** The level of a special move, from 0, or the number of a combo or a fatality. */
    val number = row[0] ushr 12 and 15
    val cost = row[0] ushr 16
    val name = text(row, 1, 6)

    /** As the game writes them, with a character for each of its signs. */
    val buttons = text(row, 7, 9)

    private fun text(row: IntArray, from: Int, size: Int) =
        String(CharArray(size * 4) { (row[from + it / 4] ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    companion object {
        const val SIZE = 16
        const val SPECIAL = 0
        const val COMBO = 1
        const val FATALITY = 2
    }
}

/** What the player does with a button in Devil May Cry 3: GamePanels::DevilControl, in its order. */
internal enum class DevilControl {
    Melee, Style, Jump, Gun, LockOn, DevilTrigger, OtherGun, OtherMelee;

    /** The bit that the button he has for it has in the pad's own word. */
    fun bit(v: GamePanelFrame): Int = v[Field.Controls] ushr 4 * ordinal and 15
}

/** One of the weapons Dante, or Vergil, has with him in Devil May Cry 3, which its reader keeps in place of the positions. */
internal class DevilArm(v: GamePanelFrame, index: Int) {
    private val bits = v.values[Field.Points.ordinal + index]

    /** Its number in the game: up to 4 for those for melee, and then the guns. Vergil's come after them. -1 when he has none there. */
    val number = if (bits < 0) -1 else bits and 0xff

    /** The first is 0. */
    val level = if (bits < 0) 0 else bits ushr 8 and 0xff
    val inHand = bits > 0 && bits ushr 16 and 1 != 0

    companion object {
        /** The two for melee come first, and then the two guns. Vergil has three for melee and the swords he throws. */
        const val COUNT = 4
        const val VERGILS = 10
    }
}

/**
 * A move of Devil May Cry 3. The game has its name only in a picture, and what to press only in a text, here in letters:
 * T, O, X, S and L for the buttons of melee, style, jump, gun and lock-on, F, B, l and r for the stick to the front, back, left
 * and right, D for any side, and a - for a pause. a is in the air, w at a wall, h to hold and m to press over and over.
 */
internal class DevilMove(bits: Int) {
    /** The number of its text in the game. In those of Vergil it is 1000 less, as others of Dante have the same. */
    val number = bits and 0xffff

    /** Which of the pictures has its name, and in which row. */
    val sheet = bits ushr 16 and 0xff
    val cell = bits ushr 24
    private val known = MOVES[number]
    val name = known?.first.orEmpty()
    val input = known?.second.orEmpty()

    /** Whether this is the better version of another move, which has the same buttons. */
    fun replaces(other: DevilMove): Boolean = other.number != number && BETTER[other.number]?.contains(number) == true

    companion object {
        /** Those of the weapon first, and then those of the style. */
        fun all(v: GamePanelFrame): List<DevilMove> =
            List(v[Field.Moves] + v[Field.StyleMoves]) { DevilMove(v.values[Field.Points.ordinal + FIRST + it]) }

        const val FIRST = 9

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

/** One of the [Field.Nearby] marks of the maps of Jak II and Jak 3, which its reader keeps in place of the positions. */
internal class JakMark(v: GamePanelFrame, index: Int) {
    private val look = v.values[Field.Points.ordinal + AT + index * SIZE + 1]

    /** Its place from the middle of the map, in the map's pixels. */
    val x = v.pointX(AT + index * SIZE) / 16f
    val y = v.pointY(AT + index * SIZE) / 16f

    /** Whether it is a guard whose field of view the small map shows. */
    val cone = look and 0x80 != 0
    val facing get() = look ushr 8 and 0x1ff
    val length get() = look and 0x7f

    /** Whether it is farther away than the game's small map reaches, in this direction. */
    val beyond = !cone && look and 0x40 != 0

    /** The number of the game's sign, and the colour it is drawn in. */
    val sign get() = look and 0x3f
    val color = if (cone) WIDE.fold(0) { c, bit -> c shl 8 or (look ushr bit and 15) * 17 } else look ushr 8 or (255 shl 24)

    companion object {
        const val TEXT = 4
        const val TEXT_SIZE = 24
        const val AT = TEXT + TEXT_SIZE
        const val SIZE = 2
        private val WIDE = intArrayOf(28, 24, 20)
    }
}

/** The emulator's side (platforms/android/app/src/main/cpp/game_panels.cpp). */
@Keep
internal object GamePanelNative {
    /** The bit of the disc's part in what [load] takes and returns. The other parts are textures in memory. */
    const val DISC_PART = 1

    /** The bit of those pictures on the disc that every scene has the same, for a game that has a part of its own for them. */
    const val LASTING_PART = 1 shl 30

    /** Copies the last sample into [output] and asks for another. All zero without one. */
    external fun read(output: IntArray)

    /** Says what the gauges on the screen draw, a bit for each [Item]. The game leaves these off its own screen if it can. */
    external fun draws(items: Int)

    /**
     * Loads the [wanted] parts of a game's pictures for a [scene] into [receiver] and returns those still missing. Takes a
     * while, but stops soon after a sample with another scene or generation.
     */
    external fun load(game: Int, generation: Int, scene: Int, wanted: Int, receiver: PictureReceiver): Int
}

/** Collects the textures of one [GamePanelNative.load], on its thread. */
@Keep
internal class PictureReceiver(private val gauges: GameGauges) {
    val textures = HashMap<String, Bitmap>()

    /** Those the game has nothing for now, such as the course while no race is on. */
    val gone = HashSet<String>()

    /**
     * Called by the emulator's side. A street map comes one square at a time, so that it is never in memory twice. A height of 0
     * means that there is none of this name now.
     */
    fun accept(name: String, width: Int, height: Int, tile: Int, pixels: IntArray) {
        if (height == 0) {
            gone += name
            return
        }
        if (tile < 0) {
            gauges.recolour(name, pixels)
            textures[name] = Bitmap.createBitmap(pixels, width, height, Bitmap.Config.ARGB_8888)
            return
        }
        val columns = gauges.mapColumns
        val map = textures.getOrPut(name) { blank(width * columns, height * columns) }
        map.setPixels(pixels, 0, width, tile % columns * width, tile / columns * height, width, height)
    }
}

internal fun blank(width: Int, height: Int): Bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
