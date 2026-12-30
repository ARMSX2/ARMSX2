// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Reads what a game shows on its own gauges (health, speed, map position) out of its memory, for a panel on a
// second screen. Each supported disc has a row in the table in GamePanels.cpp, and each game its own file with its
// reader and its pictures (see Panel.h). The readers only read: every address is a constant of the identified program,
// pointers are checked before use, and a frame whose values do not hold together is reported as invalid instead of
// drawn. ReplacedDisplay is the one thing here that writes to a game.

#pragma once

#include "common/Pcsx2Defs.h"

#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace GamePanels
{
	// The names and the order of Game and Field are repeated in GamePanelNative.kt, and a unit test compares them
	// with this file.
	enum class Game : s32
	{
		None,
		LibertyCity,
		ViceCity,
		SanAndreas,
		SanAndreas3,
		LibertyStories,
		GodOfWar2,
		SnakeEater,
		ArmoredCore3,
		Katamari,
		Burnout3,
		GranTurismo4,
		Colossus,
		RatchetClank3,
		SpiderMan3,
		RogueGalaxy,
		DragonQuest8,
		GodOfWar,
		ResidentEvil4,
		GodHand,
		Black,
		FinalFantasyX,
		AceCombat5,
		SonsOfLiberty,
		Substance,
		Scarface,
		Underground2,
		MostWanted,
		ShaolinMonks,
		DevilMayCry3,
		Sly3,
		Jak2,
		Jak3,
		WipeoutFusion,
		DirgeOfCerberus,
		SlyCooper,
		KingdomHearts,
		Persona4,
		ChampionsOfNorrath,
		DarkAlliance,
		DarkAlliance2,
		Underground,
		Carbon,
		Undercover,
		UltimateAlliance,
		ModernCombat,
		CallOfDuty3,
		Okami,
		ValkyrieProfile2,
		TalesOfTheAbyss,
		JakX,
		DevilMayCry,
		DevilMayCry2,
		MidnightClub3,
		MidnightClub3Later,
		FlatOut2,
		OutRun2006,
		DigitalDevilSaga2,
		Driver3,
		TrueCrime,
		Onimusha3,
		OnimushaDawn,
		Godfather,
		BeyondGoodAndEvil,
		FatalFrame3,
		Xenosaga,
		Stuntman,
		MagnaCarta,
		SpiderMan2,
		UltimateSpiderMan,
		HalfLife,
		LegoBatman,
		CrashTwinsanity,
		SinTzu,
		ReturnOfTheKing,
		RatchetClank,
		KingdomHearts2,
		DownhillDomination,
		DevilMayCry3Special,
		Drakengard,
		SamuraiChamploo,
		BatmanBegins,
		SonicHeroes,
		SonicUnleashed,
		SonicRiders,
		SpiderMan2002,
		EverybodysGolf4,
		ApeEscape2,
		Manhunt2,
		Sopranos,
		MostWantedBlack,
		HotShotsGolfFore,
		FinalFantasyXInternational,
		FinalFantasyXEarlier,
		GodOfWar2Europe,
		GodOfWarEurope,
		ResidentEvil4Europe,
		SanAndreasEurope,
		SanAndreasEurope2,
		ViceCityEarlier,
		ViceCityEurope,
		Underground2Europe,
		MostWantedEurope,
		MostWantedEurope2,
		CarbonCollectors,
		CarbonEurope,
		CarbonEuropeCollectors,
		CarbonRussian,
		MidnightClub3Remix,
		MidnightClub3RemixEurope,
		BlackEurope,
		ShaolinMonksEurope,
		Manhunt2Europe,
		ProjectZero3,
		SlyRaccoon,
		Sly3Europe,
		HalfLifeEurope,
		SpiderMan2Europe,
		GodfatherEurope,
		SnakeEaterOriginal,
		SnakeEaterEurope,
		DownhillDominationEurope,
		ModernCombatEurope,
		SonicUnleashedEurope,
		CallOfDuty3Europe,
		ChampionsOfNorrathEurope,
		ChampionsOfNorrathSpain,
		ValkyrieProfile2Japan,
		CrashTwinsanityEurope,
		Burnout3Europe,
		GodHandEurope,
		ScarfaceEurope,
		GranTurismo4Europe,
		Jak3Europe,
		DevilMayCry3Europe,
		DevilMayCry3SpecialEurope,
		SonsOfLibertyEurope,
		Tenkaichi3,
		Tenkaichi3Europe,
		SparkingMeteor,
		TekkenTag,
		TekkenTagEurope,
		TekkenTagJapan,
		PaRappa2,
		PaRappa2Europe,
		WrathOfCortex,
		WrathOfCortexRevised,
		Dokapon,
		Bully,
		Nascar,
		BurnoutRevenge,
		BurnoutRevengeEurope,
		Budokai3,
		SmackDown,
		SmackDownEurope,
		FatalFrame,
		KungFuPanda,
		GuitarHero,
		JustCause,
		JustCauseEurope,
		HotPursuit,
		TekkenFour,
		WarriorWithin,
		WarriorWithinEurope,
		Fifa14,
		Ultraman,
	};

	// The values of one sample. A game fills the ones it has; the rest stay 0.
	enum Field : u32
	{
		Id,
		Valid,
		Generation,
		Health,
		Capacity,
		Armour,
		Money,
		Wanted,
		Hour,
		Minute,
		Vehicle,
		Speed,
		Condition,
		East,
		North,
		Facing, // degrees clockwise from north
		Clip,
		Reserve,
		Magic,
		MagicCap,
		Rage,
		Eyes,
		Feathers,
		Stamina,
		StaminaCap,
		Camo,
		Uniform,
		Face,
		Heat,
		Energy,
		Charging,
		Selected, // which of Weapons is in hand, or -1
		Weapons,
		Diameter,
		StartDiameter, // the ball's size when the level began
		GoalDiameter, // the size to reach in this level, or 0 when there is none
		Nearby,
		// Changes when the pictures loaded for the game are no longer the right ones. Always 0 for most games.
		Scene,
		// A race. Times are in milliseconds, fractions and distances in hundredths.
		Miles, // whether Speed, which is as the game shows it, is in miles
		Gear, // 0 is reverse, and NEUTRAL stands between it and the first
		Revs,
		RedLine,
		DialEnd,
		Rank,
		Cars,
		Lap,
		Laps,
		LapTime,
		LastLap,
		BestLap,
		Shown, // bits of RaceDisplay
		Throttle,
		Brake,
		Turbo, // whether the car has one
		Boost, // in the game's own unit
		Fuel,
		Tank, // 0 when the event uses no fuel
		Halted, // whether the game's own pause menu is open
		GoldTime, // the times to beat in a licence test, like the times above, or 0 where there are none
		SilverTime,
		BronzeTime,
		Foe, // the number of the colossus to beat next, or 0 until the player has met it
		FoeHealth,
		FoeCapacity, // 0 while it is not there
		Beaten, // a bit for each colossus, the first one lowest
		HorseAway, // metres to the horse, which its place on the map does not give: that depends on the height too
		Experience, // since the last level of health
		ExperienceCap, // what the next one takes, or 0 at the last
		Unexplored, // how many pixels or cells of the area's map the player has yet to uncover, or -1 without a map
		// Spider-Man, in thousandths: Capacity of the most it can become, and Health and Healing of Capacity.
		Healing, // up to where health comes back by itself
		Adrenaline,
		HeroPoints,
		Progress, // towards the next of the points
		Indoors, // whether he is in a building, where there is no map
		InFight,
		Members, // how many the party has
		Foes, // how many kinds of enemies he fights, or -1 outside a fight
		Bank, // the money that is not on hand
		Night, // whether it is night
		Room, // stands for the area he is in, where a map shows several; in Resident Evil 4 its number on the map, or -1
		Height, // of his place, in the unit of East and North
		Spell, // which of Weapons is the magic in hand, or -1
		Keys, // the muse keys
		Trident, // whether he has it
		// Resident Evil 4. Clip and Reserve are the rounds in the weapon in hand and the ones he carries for it. Scene is the
		// part of the game that a map shows, or 0 without one.
		PartnerHealth,
		PartnerCapacity, // 0 while she is not with him
		Magazine, // how many rounds the weapon in hand holds, -1 when it never runs out, or 0 when it takes none
		CaseColumns,
		CaseRows,
		RoomsShown, // a bit for each room of the map
		RoomsEntered,
		RoomsSealed,
		Destination, // the number of the mark on the map where he has to go, or -1
		Merchants, // a bit for each merchant's mark on the map that shows now
		Dial, // which of the four forms the dial of an armored core's radar has
		Radar, // whether the machine has a radar; without one there is only the dial
		Held, // the number of the item in his hand, also of a wrench or a gadget, or 0
		// God Hand. Progress is through its Level, in thousandths, and Selected the place on the wheel that is up for choice while
		// the wheel is open, or -1.
		Level, // from 1; the last of the HAND_LEVELS says DIE instead of a number
		Tension,
		TensionCap,
		TensionNeeded, // to unleash the God Hand
		Unleashed, // whether it is
		Orbs, // what moves from the wheel cost, or in Jak and Okami what he has found
		OrbsCap,
		FirstAid, // how many kits he carries
		Grenades,
		PrimaryDone, // how many objectives of a mission are achieved
		SecondaryDone,
		SecondaryAll, // 0 when the difficulty has none
		SecondaryWanted, // how many of them the mission asks for
		Turned, // how far the game turns the map for its small one, in degrees clockwise, or in tenths of one
		// Ace Combat 5. Clip is the rounds in the gun, or -1 when they never run out, Reserve the missiles and Selected whether
		// the special weapon is chosen. East and North are in the game's own unit there, 2048 to 400 metres.
		Special, // how many the special weapon has left
		Altitude, // as the game shows it: in feet when Speed is in miles, or else in metres
		Score,
		TimeLeft, // in hundredths of a second
		Arcade, // whether it is a stage of the arcade mode, which has no wingmen but a number of targets
		Downed,
		Targets,
		Order, // what the wingmen have been told, a WingOrder, or 0 when the game does not show it
		Warnings, // bits of SkyWarning
		Reach, // how far the radar looks ahead, in the unit of East and North
		MapSide, // how much of the world the map shows that the game has in the radar's place while a button is held, or 0
		MapEast, // the middle of that map
		MapNorth,
		Jammed, // whether the game has noise on the radar
		Rings, // how many circles the game has on the radar or on the map, for what the radar of the foes sees
		// Metal Gear Solid 2. Held is the weapon, Clip and Magazine are the rounds in it, and Breath is in thousandths.
		Equipped, // the item he uses, or 0. This and Held count the squares of the picture "gear".
		Breath,
		BreathCap, // 0 while it does not count
		Others, // how many more gauges there are
		Phase, // an AlertPhase
		Alarm, // how much of the phase is left, in thousandths
		Doors, // how many walls that can move are on the radar
		Weak, // whether his life shows in another colour, as it does when there is little or he bleeds
		// Scarface. Health and Capacity are the game's own numbers, Condition is in thousandths, and Shown has the bits of
		// ScarfaceDisplay. Clip is -1 for a weapon that needs no rounds, and Magazine the grenades of a rifle that has some.
		Balls, // in thousandths
		Raging, // whether the balls are being used up in blind rage
		CopHeat, // in thousandths, like the next
		GangHeat,
		Seen, // up to 1000 how much the police have noticed of him, and up to 2000 how much of the time to get away is over
		Circles, // how many there are on the map, see CIRCLE_SIZE
		Drugs, // in grams, that he carries
		// Need for Speed. Money is -1 where the game has none, and Boost goes from -1000 to 1000 on the game's dial. In Undercover
		// Factor is in halves, or 0 without one, and Experience is what he has of the points that he needs for the next half.
		Nitrous, // in thousandths of a full bottle, up to two of them, or -1 without one
		Covered, // how much of a race without laps lies behind him, in percent, or -1 when the game does not say
		Board, // how many rows the table of the cars in the race has
		Route, // how many points the route has that the game leads him on, from next to him on
		SlowMotion, // what is left of it, in thousandths, or -1 without
		Chase, // a RoadChase
		ChaseTime, // since the police are after him, in milliseconds
		Police, // how many of them there are
		Wrecked, // how many he has put out of action
		Damaged, // and how many he has damaged
		Backup, // in how many milliseconds more of them come, or 0
		Caught, // in thousandths: 1000 when they have him, -1000 when he has lost them
		Hidden, // how much of the time is over that he has to stay out of their sight, in thousandths
		Cost, // that he causes the state in the chase, in dollars
		Bounty,
		Milestones, // how many the game lists
		Gate, // how many tollbooths he has passed, and of how many
		Gates,
		Crew, // in thousandths, how ready the one of his crew is who drives with him, or -1
		Wingman, // what that one is good at: 1 for blocking others, 2 for finding short cuts, 3 for the slipstream
		Driven, // how far he has come in a race that only ends with its time, in feet with Miles and else in metres
		Painted, // changes with the marks and the course on the map, or 0 without them
		// Shaolin Monks. Members is how many play, and Room the Scene of the map they are on, or 0 where there is none.
		Secrets, // in how many rooms they have found all there is to find
		SecretsCap, // how many have something
		// Devil May Cry 3. Scene is the mission's number, and Magic the devil trigger, of which 1000 are one of the game's runes.
		// Experience is the style's.
		Style, // in the game's own numbers
		StyleLevel, // from 0 to 2
		Triggered, // whether he is in his devil form
		Controls, // the button of each DevilControl, four bits each with the first lowest: which bit it has in the pad's own word
		Moves, // how many moves he has with the weapon in hand
		StyleMoves, // and in his style with that weapon and with the gun in hand
		// Sly 3. Scene is the number of the area with a map, or 0. East and North are in the game's own unit, about a centimetre.
		Thief, // who is played: a SlyThief
		GadgetL1, // the gadget on this button: its number in the game (the lowest 8 bits), what it costs in gadget power (the next
		GadgetL2, // 8), and whether it costs that for as long as it is held (bit 16). 0 for a button without one
		GadgetR2,
		Goals, // how many lines about the job there are in Points
		// Jak II and Jak 3. Held is the gun he used last, from 1, and Selected the one in his hands, from 0, or -1. Radar is how
		// far the game's small map reaches, in hundredths of the map's pixels, or 0 while there is none.
		// Condition is the vehicle's in percent and Boost the turbos it has, or -1 while the game does not show them.
		Gems,
		DarkEco, // in percent
		LightEco,
		Guns, // a bit for each he has: three of a kind, red, yellow, blue and dark
		Powers, // a bit for each that eco gives him: the dark Jak, then what he can do, and in Jak 3 from bit 6 on the same of the light one
		Changed, // 1 while he is the dark Jak, 2 while he is the light one
		// WipEout Fusion. Health and Capacity are the shield's, Held is the weapon, from 1, with Clip rounds where the game counts them,
		// and DialEnd is the speed at the end of the gauge. Cars are the ships that still fly. Best is of this race, and Laps is 0 where
		// there is no last one.
		Event, // a WipeoutEvent
		Pilot, // two for each of the eight teams, in the game's order
		LapRecord, // the best lap there has been on this course, in a time trial
		Factor, // by how much the points of the zone are multiplied
		Aim, // a WipeoutAim, in a challenge
		Medal, // the next one that it can bring: 0 is bronze, 2 is gold
		AimCount, // which place, how many ships or laps, or how many milliseconds
		Eliminated, // how many ships the player has destroyed, in a challenge
		// Dirge of Cerberus. Scene is the number of a map, from 1, or 0 where there is none. East and North are in sixteenths of
		// its picture's pixels, from the middle. Selected is the gun in hand, and Points has the rest of what he carries.
		StoryStep, // how far the story is in this area, from 1. What there is to do and the marks go by it
		Materia, // the kind of the materia that the gun in hand has, from 1, or 0
		MateriaLevel, // and its level, from 1
		Ailments, // a bit for each abnormal state he is in, by the game's own numbers, of which 1 to 4 have an icon
		Chain, // how many he has beaten in a row, or 0
		Chosen, // which row of the bag is the item that he can use now, or -1
		BagRows,
		Bagged, // how many places of the bag are taken, which can be more than there are rows
		BagCap,
		Killchains, // since the start of the chapter, like the next ones
		Accuracy, // in percent
		Criticals,
		Tasks, // what else the game counts in this chapter, such as civilians that he has saved
		Chapter, // the row of its name in a picture of the panel, or 0
		// Sly Cooper. Scene is the world, from 1 to 5, THIEF_HIDEOUT in the hideout, whose rooms have the maps of all of them, or 0 in
		// Paris, which has none. Room is the level's number in its world, Progress how much of the game is done, in percent, Selected
		// the move that the button does, or -1, and Powers has a bit for each that he can choose.
		Lives,
		Charms, // how many hits they still take
		Bottles, // the clues of this level that he has found
		BottlesCap, // 0 where there are none
		// Persona 4. Scene is the number of the persona that the hero has now, or -1. Members are the party with him first, and
		// Selected is the one of them whose turn it is in a fight, or -1. East and North are where he is on the floor's map, in
		// hundredths of a cell from its upper left corner. Points has the rest.
		PersonaPlace, // a P4Place
		Day, // counted from the 1st of April, which is 0, with P4_HOLIDAY, or -1
		TimeOfDay, // which of the game's words for it, or -1
		Weather, // which of the game's pictures for it, or -1 where the game shows none
		PersonaLevel, // of the persona that the hero has now
		Missing, // how many points of experience it needs for the next level
		Mapped, // which map it is, as the picture "cells" says too, or 0 without one
		// Champions of Norrath and both parts of Dark Alliance. Reserve is the arrows, or -1 without any, East and North are in
		// hundredths of the map's cells, from its western and southern edge, and Points has the skills and the marks. Face is the
		// number of the frame with his face in Dark Alliance, and Selected the spell that he casts in the first part, or -1.
		HealthPotions,
		ManaPotions,
		Burden, // what he carries weighs, in tenths
		BurdenCap,
		Learning, // whether he has reached a new level and not yet chosen what to learn
		View, // where the camera looks, like Facing
		Uncovered, // goes up with what is uncovered of the map, and is 0 without a map
		Area, // stands for the area he is in
		Quests,
		Words, // stands for everything in the picture "words"
		// Battlefield 2: Modern Combat. Health is in thousandths, and Condition the same of the Vehicle he is in, whose picture's name
		// that stands for, or 0 on foot and at a fixed gun. Held is the picture of the weapon of either, or -1 on foot and in a seat
		// without one. While he uses one of them he has no Weapons of his own. East and North are in sixteenths of the map's
		// pixels, from its upper left corner, and Radar is how far the game's radar reaches in them, or 0 while there is none. Boost
		// has 1000 for each of its five levels, Factor is 0 while the points count once, and Goals stands for the texts of the goals.
		Kit, // the kind of soldier, from 1
		Pose, // whether he stands, crouches, lies or swims
		Seats, // two bits for each of the vehicle's: 1 for a free one, 2 for a taken one
		Played, // for how long, in seconds
		Effort, // a CombatEffort, or 0 while the game does not show it
		// Call of Duty 3. Radar is 1 while the game shows its compass, 2 while it has a map of the roads in the compass's place, and 0
		// without either. Facing is how far that is turned, in tenths of a degree. East and North are his place on the map, from its
		// upper left corner in parts of DUTY_MAP, and Scene stands for the map or is 0. Held and Weapons are the numbers of the weapon in hand and of the other one, or 0. Clip, Reserve, Grenades and
		// Special, the smoke grenades, are -1 while the game has none to show, and Kit is 1 for the grenades of the other side. In a
		// tank Vehicle is 1 and Condition its health in thousandths. Goals stands for all texts.
		// Valkyrie Profile 2. Money is his OTH, and Room the game's number of the room or the part of a town that he is in. Members
		// are the party. In a dungeon Mapped stands for its map, as the picture "rooms" says too, and East and North are where the
		// player is in his room, in the game's own unit. In a fight Mapped stands for the battlefield, as the picture "field" says too,
		// Nearby are the foes that still stand, and Selected is the one of them that the game points at, or -1. Points has the rest.
		ValkyriePlace, // a Vp2Place
		Crystals, // the magic crystals that he has
		Outfit, // stands for the abilities, the equipment and the skills of the party, as the picture "outfits" says too
		Treasures, // how much of the treasure of the dungeon he has found, in percent, or -1 without any
		Explored, // how many of its rooms he has been in, in percent
		ActionPoints, // in a fight, of 100
		HeatLeft, // what is left of the heat gauge in a fight, of 100
		Leading, // the one of Members whom the player moves in a fight, or -1
		// Tales of the Abyss. Scene is the picture of the world map that goes with the story, from 1, East and North are the party's
		// place on it in hundredths of its pixels from the upper left corner, and Played is the time that the game counts. Members
		// are the party in its order, or the ones in a fight, where Selected is the one that the player moves, or -1.
		AbyssPlace, // an AbyssWhere
		AbyssDiary, // stands for the newest page of the synopsis, or 0 without any
		// Devil May Cry. Scene is the number of the mission's picture in the lowest 8 bits, then the part of the game that he is in and
		// then the mission as the game's map counts them. Room is his room there with its part of the game above the lowest 8 bits, or
		// -1 where the game has no map, East and North his place in tenths of the map's units, and Facing goes from its upper edge.
		// 120 of Magic are one of the game's runes. Held is the place of the devil arm in the game's menu, Equipped the number of the
		// gun, Weapons a bit for each he owns, as the game numbers them in his bag, and Powers a bit for each move he has learned.
		// Style is the word for his fighting, from 1, or 0 while it does not show, and TimeLeft is -1 without a clock. Foe is which
		// name in the game's files belongs to the one with a bar, from 1, or 0 while the game has not told it.
		// Devil May Cry 2. Scene is the number of the map in the lowest 8 bits, which are the missions of the one and from 20 on those of
		// the other, then whom one plays and then which swords. Room is the view of the map, or -1 without a map. Held is the sword,
		// Equipped the gun, and Weapons a bit for each of four guns and then of four swords. Triggered is 2 for the greater change. Foe
		// is the game's number of its name, from 1, and Style the word for the fighting, from 1 for the best one, or 0 while none shows.
		// The Godfather. East and North are his place in sixteenths of the map's pixels, from its upper left corner. Healing is up to
		// where health comes back, and Progress how much of the next level of respect he has. Room is the game's number of the
		// neighborhood, or -1, Heat what the police think of him there, from 0 to 5, Chase how far they are with him in thousandths, or
		// -1, and Selected the place of the weapon in his hands. Words stands for the pictures "texts" and "places". Points has the
		// five families with the level of their vendetta, from 0, and a bit for a war, then what he carries, and then the marks that
		// move.
		// Beyond Good & Evil. Health is in half hearts. East and North are the player's place on the map in sixteenths of its own unit,
		// to the right and up, Facing goes from its upper edge, and Storey is the floor. Mapped stands for the map, as the picture
		// "layout" says too, or is 0 without one, and Words for the picture "texts". Held is the thing that the game has beside her
		// face, or -1, and BagRows how many things she has. Points begins as HILLYS_PLAYED and the others say, and has for each
		// thing its icon with the sheet in bit 8, how many there are from bit 16 on, and bit 9 for the one that is Held.
		Storey, // the floor of the map that he is on, 0 for the first one
		Tally, // what the game counts beside its clock in some secret missions, or -1
		InMenu, // whether the game shows its own menu, with gauges of its own
		// Digital Devil Saga 2. Scene is the number of the area whose map the game has, or 0 without one, and Mapped stands for what
		// the player has seen of it, as the picture "seen" says too. East and North are his place on the map in the game's own unit,
		// Storey its floor there, from 0, and Facing and View go from north. Members are the party, those who fight first. In a fight
		// Selected is the one of Members whose turn it is, or -1.
		SagaPlace, // a Dds2Place
		SolarNoise, // from 0, which is the least, to 8 and down again to 15
		TurnIcons, // in a fight: two bits for each icon that is left, 1 for a half one and 2 for a whole one, and DDS2_ENEMIES_TURN
		// Driv3r. Health, Heat (his felony) and Condition (of the car) are in thousandths, Shown has the bits of DriverDisplay, and
		// Scene is the city, from 1, or 0 without a map. Held is the weapon, from 1, Reserve is -1 when it never runs out, and TimeLeft
		// can be below 0. Chase is 1 while the police are after him.
		DriverMeters, // how many the game has in the middle at the top, up to two
		DriverFirst, // the first of them: a DriverMeter (from bit 16) and its level in thousandths
		DriverSecond, // the second one
		// True Crime: New York City. Health, Stamina, Wanted (his complaints) and Progress (to the next Rank) are in thousandths. Held is
		// the number of the weapon's picture, from 1, Clip its rounds and Magazine how many it can have, or what a weapon without rounds can
		// still take. East and North are the place on the map in sixteenths of its pixels, or -1. Vehicle is 1 for a car and 2 for a motorcycle.
		TrueCrimeLeft, // like Held, Clip and Magazine for the weapon in his left hand
		TrueCrimeLeftClip,
		TrueCrimeLeftRoom,
		TrueCrimeStance, // the way he fights, from 1, or 0 with a weapon
		TrueCrimeSides, // the damage of the car in front, behind, left and right, the first one lowest, with 250 for all of it
		TrueCrimeGood, // the points of a good cop and of a bad one
		TrueCrimeBad,
		TrueCrimeSouth, // how much crime there is in the first ten of the precincts, from 0 to 3, two bits for each and the first one lowest
		TrueCrimeNorth, // in the others
		// Onimusha 3. Scene is the number of the map in the lowest 8 bits, or SAMURAI_NO_MAP, and then the hero. East and North are his place in
		// his room in the game's own unit, to the right and down, and Facing goes from the upper edge. Health and Capacity are in tenths of the
		// pixels that the game's gauge has, as are Magic and MagicCap, which belong to the weapon in hand. Held is what the game calls that
		// weapon and Orbs the purple souls. Level is how many thousands of red souls he has, and Experience what is left of them. Special is the
		// kind of arrows that he shoots, from 1, or SAMURAI_GRENADES, or 0 for a hero without either, and Clip how many are left, or -1 when they
		// never run out. TimeLeft is -1 without a clock. While he is changed, Triggered is 1, and Tension of TensionCap is the time that he stays
		// so.
		// Onimusha: Dawn of Dreams. Scene has which picture the map has in the lowest 6 bits, or DAWN_NO_MAP, and from DAWN_WHO_SHIFT on for
		// both heroes on the way, each in DAWN_WHO_BITS, who it is, or DAWN_NOBODY, and from the fourth bit the number of the weapon. Held is
		// which of the two one plays. Destination is what the game calls the thing that is the map, or 0. Orbs is how many thousands of souls they have, and
		// Experience what is left of them. Style is the order for the other hero: 0 to 2, or 3 for what only that one can do.
		// Fatal Frame III. Area is the place's name, by its number in the list of the names, and Score the points for the camera.
		TormentedLenses, // the lenses in the camera, four bits each with the first lowest and 15 for none, and from bit 12 on how many can be there
		TormentedOrbs, // how many orbs of spirit the camera can hold for its lenses
		TormentedSpirit, // what they hold, 100 for each
		TormentedCandle, // what is left of the candle, from 4 to 1, or 0 without one that burns
		TormentedFlash, // how many flashes Rei has left, or -1
		TormentedStone, // what is left in Miku's stone, in thousandths, or -1
		// Stuntman. Scene is a StuntmanPoster, Level which scene of the film or which of the driving games it is, from 1, and Event a
		// StuntmanTest in a driving game. Throttle is the bow in the dial and Condition what is left of the car, both in thousandths.
		// Shown has the bits of StuntmanDisplay, LapTime is the clock, and TimeLeft what counts down. Score is
		// how much of the scene is done, in percent. Gate and Gates are tokens in a game with those. Points has the stunts, and from
		// STUNTMAN_NAME_AT on the scene's name.
		StuntmanStunts, // how many the scene has
		StuntmanNeeded, // how much of it has to be done, in percent
		StuntmanSign, // what the game has in its upper right corner, as in Points
		StuntmanPenalty, // the seconds that the driver has lost
		StuntmanLap, // since the start of this lap
		// Magna Carta: Tears of Blood. Members is how many are in Points. Scene is the number of the picture of the small map, or 0. East
		// and North are the player's place on it, to the right and down in sixteenths of its dots, and Facing goes clockwise from its upper
		// edge. In a fight there is no map.
		MagnaTurn, // how many quarters of a circle the game turns the map, clockwise
		MagnaChi, // how much there is of each of the eight elements, four bits for each and the first one lowest, or -1 in a place without any
		MagnaLead, // the party's gauge for leadership in a fight, in thousandths, and what one turn takes of it
		MagnaLeadCost,
		MagnaFoeLead, // the same for the other side
		MagnaFoeLeadCost,
		// Ultimate Spider-Man. This, Face and Foe are the numbers of portraits, or 0, and all health is in thousandths.
		Partner,
		// Shadow of the Colossus, all in thousandths.
		ColossusCharge, // how strong a stab or an arrow would be now, or 0. The game can leave it at 1000 when he prepares neither
		ColossusStab, // how strong the stab was that the game's gauge still flashes for, or 0
		ColossusFlash, // how bright that flash is now
		Points,
	};

	/// What an event has on the game's own display.
	enum RaceDisplay : s32
	{
		SHOWS_RANK = 1,
		SHOWS_LAP = 2,
		SHOWS_CLOCK = 4,
		SHOWS_LAST = 8,
		SHOWS_BEST = 16,
		SHOWS_POINTS = 32, // for which the drivers are ranked in place of their times
		SHOWS_SPEEDS = 64, // or for the sum of their speeds at some places
	};

	/// What Scarface has on its own display. It takes some of it away in missions and in buildings, and all of it in films.
	enum ScarfaceDisplay : s32
	{
		SHOWS_MAP = 1,
		SHOWS_HEALTH = 2,
		SHOWS_BALLS = 4,
		SHOWS_WEAPON = 8,
		SHOWS_CASH = 16,
		SHOWS_BANK = 32,
		SHOWS_DRUGS = 64,
		SHOWS_COPS = 128,
		SHOWS_GANGS = 256,
	};

	/// What Points begins with in Beyond Good & Evil: whom the player moves, by the game's own numbers, who is with them, or -1, the
	/// half hearts that one has and can have, the pearls, how many floors the map has, how many kinds of animals she has
	/// photographed, and the first of her things.
	inline constexpr u32 HILLYS_PLAYED = 0, HILLYS_FRIEND = 1, HILLYS_FRIEND_HEALTH = 2, HILLYS_FRIEND_CAPACITY = 3;
	inline constexpr u32 HILLYS_PEARLS = 4, HILLYS_FLOORS = 5, HILLYS_ANIMALS = 6, HILLYS_THINGS = 7;
	inline constexpr u32 HILLYS_MOST_THINGS = 40;

	/// Whose poster a scene of Stuntman has.
	enum class StuntmanPoster : u8
	{
		None,
		London,
		Egypt,
		Switzerland,
		Bangkok,
		Monaco,
		Louisiana,
		Show1,
		Show2,
		Show3,
		Show4,
		Show5,
		DrivingGames,
		Constructor,
	};

	/// What a driving game of Stuntman counts, by the game's own numbers.
	enum class StuntmanTest : s32
	{
		Tokens = 1,
		Gates,
		Laps,
	};

	enum StuntmanDisplay : s32
	{
		STUNTMAN_CLOCK = 1,
		STUNTMAN_COUNTDOWN = 2,
		STUNTMAN_DAMAGE = 4,
	};

	/// A stunt has its share of the scene in percent in the lowest 7 bits, then one more than the number of its sign, or 0 while the
	/// game has not shown that, and what has become of it.
	inline constexpr u32 STUNTMAN_STUNTS = 24, STUNTMAN_ICONS = 27, STUNTMAN_ICON_SHIFT = 8;
	inline constexpr u32 STUNTMAN_MIRRORED = 1 << 16, STUNTMAN_UPRIGHT = 1 << 17;
	inline constexpr u32 STUNTMAN_ACTIVE = 1 << 18, STUNTMAN_DONE = 2 << 18, STUNTMAN_MISSED = 3 << 18;
	inline constexpr u32 STUNTMAN_NAME_AT = 32, STUNTMAN_NAME_SIZE = 8; // up to 31 letters, four to a value with the first lowest
	inline constexpr std::string_view STUNTMAN_LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:-'!/%&";

	/// In Magna Carta Points begins with two numbers for each member of the party: who it is, by the game's own number, from bit 8 on the
	/// level, from bit 16 on the experience for the next level in percent, and MAGNA_FIGHTS; and then health, with the most of it in the high
	/// half. After them there is the name of the place, four letters to a value with the first lowest. Then it has what the small map shows,
	/// two numbers for each: its place like East (high half) and North, and what it is with its direction like Facing from bit 8 on.
	/// In a fight there is more about each of those who fight, in the same order and in place of the map: the element of the skill that is
	/// chosen, from 1 on, with bits of MagnaSkill; the name of the skill and that of the style.
	inline constexpr u32 MAGNA_MEMBERS = 11, MAGNA_PERSON_SIZE = 2;
	inline constexpr u32 MAGNA_TEXT_AT = MAGNA_MEMBERS * MAGNA_PERSON_SIZE, MAGNA_TEXT_SIZE = 6;
	inline constexpr u32 MAGNA_MARK_AT = MAGNA_TEXT_AT + MAGNA_TEXT_SIZE, MAGNA_MARK_SIZE = 2, MAGNA_MARKS = 18, MAGNA_KINDS = 9;
	inline constexpr u32 MAGNA_FIGHTS = 1 << 24; // is one of the up to three who fight
	inline constexpr u32 MAGNA_FIGHTERS = 3, MAGNA_FIGHTER_AT = MAGNA_MARK_AT, MAGNA_FIGHTER_SIZE = 11, MAGNA_NAME_SIZE = 5;
	enum MagnaSkill : s32
	{
		MAGNA_CROSS = 1 << 4, // the first of its three buttons is cross and not circle, and in the next two bits the others
		MAGNA_KNOWN = 1 << 7, // the game shows which buttons they are
		MAGNA_CHOSEN = 1 << 8, // the one that the player moves
	};
	inline constexpr u32 MAGNA_ELEMENTS = 8, MAGNA_FACES = 13;
	inline constexpr std::string_view MAGNA_LETTERS = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";

	/// What The Godfather has on its own display.
	enum GodfatherDisplay : s32
	{
		FAMILY_GAUGES = 1, // health, respect and money
		FAMILY_MAP = 2,
	};

	/// Scarface's map has Circles circles, which are at the end of Points and leave the rest of it to the markers. Each has its
	/// place and its radius in decimetres. They are areas that he has to get out of or must not enter.
	inline constexpr u32 CIRCLE_SIZE = 2;
	inline constexpr u32 CIRCLE_COUNT = 12;
	/// In place of a colour: whether what a marker of Scarface stands for is on a higher or on a lower level.
	inline constexpr s32 MARKER_ABOVE = 0x100, MARKER_BELOW = 0x200;

	inline constexpr s32 NEUTRAL = -1;

	/// Stands for a time that has not been set yet, and for a distance there is no sense in giving.
	inline constexpr s32 NO_TIME = -1;
	inline constexpr s32 NO_GAP = INT32_MIN;

	/// Points holds this many positions around the player, each two signed 16-bit offsets (x high, y low). In a race it
	/// holds two values for each of Nearby cars, the player's first: the position on the track map, in hundredths of
	/// its pixels from its centre, and how far the car is ahead of the player.
	inline constexpr u32 POINT_COUNT = 64;

	/// After them, what only games with very many marks have. In Drakengard they are Nearby soldiers of the mission: each has its place
	/// on the map in 32767ths from the upper left corner, to the right in the upper 16 bits and down in the 15 below, and the lowest bit
	/// says whether it is a target. In Manhunt 2 there are Nearby marks of the radar, with MANHUNT_MARK_SIZE numbers each.
	inline constexpr u32 Crowd = Points + POINT_COUNT;
	inline constexpr u32 CROWD_COUNT = 384;
	inline constexpr u32 FRAME_SIZE = Crowd + CROWD_COUNT;
	using Frame = std::array<s32, FRAME_SIZE>;

	/// In a Grand Theft Auto game Points holds MARKER_SIZE values for each of Nearby markers of the game's radar instead,
	/// the ones to draw on top first: the position on the map in decimetres (east high, north low), and the colour (the
	/// upper 24 bits), MARKER_NEAR and the number of the game's icon. A marker without an icon has MARKER_PLAIN there, with
	/// its size (0 to 15, in the game's own unit) in the four bits below and its MarkerForm in the last two.
	inline constexpr u32 MARKER_SIZE = 2;
	inline constexpr u32 MARKER_COUNT = POINT_COUNT / MARKER_SIZE;

	/// Stands for Turned where that is in tenths of a degree, while a film runs or it cannot be told. The map stays as it was then.
	inline constexpr s32 KEEPS_TURN = 3600;

	/// Set for a marker that shows only while it is on the map. The others wait on the rim, in their direction.
	inline constexpr u32 MARKER_NEAR = 0x80;

	/// Set for a marker without an icon. The numbers of the icons are smaller than this.
	inline constexpr u32 MARKER_PLAIN = 0x40;

	/// The form of a marker without an icon: a triangle when what it marks is higher up or lower down than the player.
	enum class MarkerForm : u32
	{
		Square,
		Above,
		Below,
	};

	// In Shadow of the Colossus Points holds places on the game's own map instead, in decimetres (east high, north low): the
	// horse's, which counts if Nearby is 1, and then one for each of the colossi, which counts if Beaten has its bit.

	/// In Armored Core 3 Points holds this many values for each of Weapons weapons instead: the rounds it has left (high
	/// half) and at most (low half, 0 for one that needs none), its Mount, and the game's word for its kind, 16 characters
	/// padded with spaces, four to a value with the first lowest.
	inline constexpr u32 WEAPON_SIZE = 6;

	/// After the weapons comes the radar, in thousandths of its range from the player's machine. First there are RADAR_BORDERS
	/// values for the two borders of the mission's area, the inner one first: how far to the east of him its sides are, and how
	/// far to the north, each value with the side of the game's first corner in the high half. RADAR_FAR stands for all
	/// that is as far or farther. Then there are Nearby marks, a value each: how far it is to the right of him (from bit 21)
	/// and ahead of him (from bit 10), both signed numbers of 11 bits, its RadarMark (from bit 8), and how much lower than
	/// he it is, a signed number of 8 bits, where RADAR_LOWEST stands for the height at which its colour stops changing.
	/// Facing is in tenths of a degree there.
	inline constexpr u32 RADAR_BORDERS = 4;
	inline constexpr s32 RADAR_FAR = 30000;
	inline constexpr s32 RADAR_LOWEST = 127;

	/// What a mark on the radar of Armored Core 3 stands for, in the game's own numbers.
	enum class RadarMark : u32
	{
		Foe,
		Missile,
		Friend,
	};

	/// In Metal Gear Solid 2 Points holds GEAR_SIZE values each for the weapon and for the item he uses instead: the name, up to
	/// GEAR_NAME characters in ASCII, four to a value with the first lowest, and how many he has (high half) and can carry (low
	/// half, 0 where the game shows no such count). Then come up to MOST_OTHERS more gauges, OTHER_SIZE values each: the name, how
	/// full it is, in thousandths, and the colours of its empty and of its full end, 0xRRGGBB.
	inline constexpr u32 GEAR_SIZE = 4;
	inline constexpr u32 GEAR_NAME = 12;
	inline constexpr u32 OTHERS_AT = 2 * GEAR_SIZE;
	inline constexpr u32 OTHER_SIZE = GEAR_SIZE + 2;
	inline constexpr u32 MOST_OTHERS = 3;

	/// After these come Nearby marks on the radar and then Doors walls, BLIP_SIZE values each. A place on the radar is how far it
	/// is from its middle to the right (from bit 21) and down (from bit 10), both signed numbers of 11 bits in RADAR_STEP of the
	/// game's unit. The first value of a mark has its place, what it stands for (from bit 0: 0 for the player, 1 for one who has
	/// noticed nothing, 2 for one who fights, 3 for one who looks for him) and BlipLook. The second one has its field of view:
	/// where that looks (from bit 0, 4096 for a full turn, 0 is down on the radar and 1024 to the right), its angle (from bit 12, 16 for a full turn) and how far it goes (from bit 18, in RADAR_STEP). The two values of
	/// a wall have its ends, and the first one WallLook.
	inline constexpr u32 BLIPS_AT = OTHERS_AT + MOST_OTHERS * OTHER_SIZE;
	inline constexpr u32 BLIP_SIZE = 2;
	inline constexpr u32 MOST_BLIPS = 14;
	inline constexpr s32 RADAR_STEP = 10;

	enum BlipLook : u32
	{
		BLIP_FOUND = 4, // by a sensor
		BLIP_ALWAYS = 8, // it is on the radar whatever the state
		BLIP_ELSEWHERE = 16, // on another floor
		BLIP_NOISE = 32, // it can be heard
		BLIP_SEES = 64, // its field of view shows
		BLIP_AWAY = 128, // it is further away, in the direction of this place on the ellipse that just fits into the radar
	};

	enum WallLook : u32
	{
		WALL_LOCKED = 1,
		WALL_ELSEWHERE = 2,
	};

	/// What the radar of Metal Gear Solid 2 has on it, the bits of Radar.
	enum RadarShows : u32
	{
		RADAR_ON = 1, // it is on the game's screen, if only with the word for the phase
		RADAR_WALLS = 2,
		RADAR_MARKS = 4,
	};

	/// The states of alarm of Metal Gear Solid 2, in the game's own numbers. The radar works in the first and in Caution.
	enum class AlertPhase : s32
	{
		None,
		Alert,
		Evasion,
		Caution,
		Jammed,
	};

	/// In Ratchet & Clank Points holds this many values for each of Weapons weapons instead, in the order of the game's
	/// menu: the rounds it has left (high half) and at most (low half, 0 for one that needs none), and then its number in
	/// the game (from bit 16), its version (from bit 8, the first is 1) and how far it is to the next one in percent (100
	/// at the last). East and North are the player's place on the area's map there, in hundredths of its pixels from its
	/// centre, and Facing counts from the map's top.
	inline constexpr u32 GUN_SIZE = 2;

	/// In Spider-Man 3 Points holds Nearby markers like those of a city, but at most this many. From WAYMARK_DISTANCES on it
	/// holds the metres to each as the game shows them, and from WAYMARK_TEXT on what the player has to do, in ASCII, four
	/// characters to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 WAYMARK_COUNT = 15;
	inline constexpr u32 WAYMARK_DISTANCES = 30;
	inline constexpr u32 WAYMARK_TEXT = 45;
	inline constexpr u32 WAYMARK_TEXT_SIZE = POINT_COUNT - WAYMARK_TEXT;

	/// In Dragon Quest VIII Points holds this many values for each of Members characters: the name, up to MEMBER_NAME
	/// characters in ASCII, four to a value with the first lowest; the health left (high half) and at most (low half); the
	/// same of magic; the experience that the next level takes, or 0 at the last; and the level (the lowest 8 bits), the
	/// steps of tension from 0 to 4 (from bit 8) and a bit for each Ailment (from bit 16).
	inline constexpr u32 MEMBER_SIZE = 7;
	inline constexpr u32 MEMBER_NAME = 12;

	/// From FOES_AT on it holds this many values for each of Foes kinds of enemies in a fight: the name, up to FOE_NAME
	/// characters, and how many there are. Outside a fight it holds the name of the place there, up to PLACE_NAME
	/// characters. East, North and Height are in tenths of the game's unit.
	inline constexpr u32 FOES_AT = 4 * MEMBER_SIZE;
	inline constexpr u32 FOE_SIZE = 7;
	inline constexpr u32 FOE_NAME = 24;
	inline constexpr u32 MOST_FOES = 4;
	inline constexpr u32 PLACE_NAME = 52;

	/// What can be wrong with a character of Dragon Quest VIII.
	enum class Ailment : u32
	{
		Paralysed,
		Asleep,
		Confused,
		Envenomated,
		Poisoned,
		Dazzled,
		Fizzled,
		Cursed,
	};

	/// In the first God of War Points holds this many values for each of Weapons relics instead, in the order of the game's
	/// power-up menu: the level (the first is 1, and 0 stands for one the player does not have), the red orbs still missing
	/// for the next one, and what that costs altogether (both 0 at the last level).
	inline constexpr u32 RELIC_SIZE = 3;
	inline constexpr u32 RELIC_COUNT = 6;

	/// In Resident Evil 4 Points holds a value for each of Weapons items in the case instead: the item's number in the game
	/// in the lowest bits, then its count (for a weapon the rounds in it, or CASE_COUNT_MAX when it never runs out), the
	/// column and the row of its upper left square, and its turn: quarters clockwise, and from 4 on with left and right
	/// changed before that. Selected is the one in hand. East and North are in the game's own unit there, about a
	/// millimetre, from the origin of the room.
	inline constexpr u32 CASE_COUNT = 8, CASE_LEFT = 18, CASE_TOP = 22, CASE_TURN = 25;
	inline constexpr u32 CASE_COUNT_MAX = 1023;

	/// How many pixels a square of the case is wide in the pictures of its items.
	inline constexpr int CASE_SQUARE = 64;

	/// In Half-Life Weapons has a bit for each weapon he carries, by the game's number for it, from 1 to HALF_LIFE_WEAPONS - 1, and
	/// Selected is the number of the one in his hand, or 0. Points holds the rounds of the other kind the one in his hand fires, or
	/// -1, then for each weapon the rounds in it (high half, -1 when it is not loaded) and those he has for it (low half, -1 when it
	/// takes none), and from HALF_LIFE_WEAPONS on the most of the latter.
	inline constexpr u32 HALF_LIFE_WEAPONS = 16;

	/// In LEGO Batman Members is how many of the two heroes are there, and Points has LEGO_BATMAN_VALUES for each of them and then what
	/// both have together.
	enum LegoBatmanHero : u32
	{
		LEGO_BATMAN_THERE,
		LEGO_BATMAN_PICTURE, // the number of his picture, or -1 when he has none
		LEGO_BATMAN_PLAYED, // whether someone plays him; the game has the other one paler and without hearts
		LEGO_BATMAN_VEHICLE, // whether he is in one, which makes the hearts silver
		LEGO_BATMAN_HEARTS,
		LEGO_BATMAN_FULL_HEARTS,
		LEGO_BATMAN_STUDS, // or -1
		LEGO_BATMAN_STUD, // the kind of stud next to their number: silver, gold, blue, or purple
		LEGO_BATMAN_VALUES,

		/// After those of the two: by how much the extras that are on multiply their studs, or 1.
		LEGO_BATMAN_FACTOR = 2 * LEGO_BATMAN_VALUES,
	};
	inline constexpr s32 LEGO_BATMAN_MOST_HEARTS = 12;

	/// In Crash Twinsanity Points holds these instead. The game has everything after the head in its pause menu.
	enum TwinsanityValue : u32
	{
		TWIN_WUMPA, // or -1 where the game has no counters
		TWIN_LIVES, // or -1
		TWIN_HEAD, // who is played: Crash, Cortex, Coco, Nina, the evil Crash, the Mechabandicoot, or TWIN_HEADS for none of them
		TWIN_TITLE, // the number of the picture of the place's title
		TWIN_CRYSTALS,
		TWIN_GEMS, // a bit for each gem found in this place: blue, clear, green, purple, red, yellow
		TWIN_PERCENT,
	};
	inline constexpr s32 TWIN_HEADS = 6;

	/// In Batman: Rise of Sin Tzu Members is how many of the two players' gauges show, and Points has TZU_GOAL_VALUES for each of
	/// two goals, then the time left, and from TZU_PLAYERS on TZU_PLAYER_VALUES for each player.
	enum TzuGoal : u32
	{
		TZU_GOAL_ICON, // a bomb, a civilian, an enemy, or -1
		TZU_GOAL_DONE, // or -1 without numbers
		TZU_GOAL_ALL,
		TZU_GOAL_VALUES,
	};
	inline constexpr u32 TZU_SECONDS = 2 * TZU_GOAL_VALUES, TZU_PLAYERS = TZU_SECONDS + 1; // the seconds are -1 without a clock
	enum TzuPlayer : u32
	{
		TZU_THERE,
		TZU_SIGN, // Batman's, Nightwing's, Robin's, Batgirl's, or -1
		TZU_HEALTH, // in thousandths
		TZU_POWER, // in percent
		TZU_NUMBER, // the one at the end of the upper bar
		TZU_GADGET, // which one is in hand: a batarang, an electric one, one that is both electric and bounces, one that bounces, the
		// grapple, a flash pellet, a smoke pellet, or -1
		TZU_PLAYER_VALUES,
	};

	/// What Points has in The Return of the King.
	enum KingValue : u32
	{
		KING_HERO, // Gandalf, Aragorn, Gimli, Sam, Legolas, Frodo, Pippin, Merry, Faramir
		KING_WEAPON, // a staff, Aragorn's sword, an axe, a bow, another sword, and those of Sam, Faramir, Merry and Pippin, or -1
		KING_HEALTH, // in thousandths, like the next two
		KING_MOMENTUM, // how much of the ring is full, for hitting without being hit
		KING_EXPERIENCE, // how much of the way to the next level is done
		KING_ARROWS, // or whatever else he can throw or shoot, or -1
		KING_POINTS, // or -1
		KING_NEEDED, // for the next level, or -1
		KING_VALUES,
	};

	/// In Downhill Domination Points holds these instead.
	enum DownhillValue : u32
	{
		DOWNHILL_SPEED, // in the units on the bicycle computer
		DOWNHILL_SECONDS,
		DOWNHILL_SCORE,
		DOWNHILL_HEALTH, // in thousandths, like the next one
		DOWNHILL_BOOST,
		DOWNHILL_WEAPON, // his fist, his foot, his hip, a stick, or a bottle; -1 in a kind of race that has none on the screen
		DOWNHILL_BOTTLES,
		DOWNHILL_PLACE,
		DOWNHILL_RIDERS,
		DOWNHILL_DESCENTS, // for each rider, the player first: how much of the way down is behind him, in thousandths, or -1
		DOWNHILL_NAME = DOWNHILL_DESCENTS + 10, // three words of Latin-1 for the weapon in the European edition
	};
	inline constexpr u32 DOWNHILL_WEAPONS = 5;

	/// The values of Drakengard, in Points.
	enum DrakengardValue : u32
	{
		DRAKENGARD_HERO, // his place, like that of the soldiers in Crowd, or -1
		DRAKENGARD_SECONDS, // that are left, or -1
		DRAKENGARD_HEALTH,
		DRAKENGARD_MOST_HEALTH,
		DRAKENGARD_MAGIC,
		DRAKENGARD_MOST_MAGIC,
		DRAKENGARD_CHAIN, // or 0 while the game does not show it
		DRAKENGARD_KILLS,
		DRAKENGARD_LEVEL,
		DRAKENGARD_EXPERIENCE, // on the way to the next level, in thousandths
		DRAKENGARD_WEAPON_LEVEL, // from 1 to 4, or 0 without a weapon
		DRAKENGARD_WEAPON_KILLS,
		DRAKENGARD_WEAPON_NEEDS, // kills for its next level, or 0 on the last
		DRAKENGARD_WEAPON_NAME,
	};
	inline constexpr u32 DRAKENGARD_NAME_SIZE = 6;

	/// The values of Samurai Champloo, in Points.
	inline constexpr u32 CHAMPLOO_MOST_STEPS = 32, CHAMPLOO_MOST_FOES = 12;
	enum ChamplooValue : u32
	{
		CHAMPLOO_HERO, // Jin, Mugen or Worso
		CHAMPLOO_HEALTH, // in thousandths, like the next two
		CHAMPLOO_WEAPON,
		CHAMPLOO_TENSION,
		CHAMPLOO_GOLD,
		CHAMPLOO_COINS,
		CHAMPLOO_TRICK,
		CHAMPLOO_SECONDS,
		CHAMPLOO_MAP, // 1 where the game has a map
		CHAMPLOO_ACROSS, // his place on it, in sixteenths of a pixel
		CHAMPLOO_DOWN,
		CHAMPLOO_ANGLE, // in degrees: 0 is down the map, and 90 to the right
		CHAMPLOO_STEPS, // of the combo window
		/// Each has its button (3 bits), the number of the step before it or 0 (6), how far it is to the right of the first (9) and
		/// below it (9), and whether he does it now.
		CHAMPLOO_STEP,
		/// Nearby of them: from him to the right in the upper half, and down in the lower one, in sixteenths of a pixel of the map.
		CHAMPLOO_FOES = CHAMPLOO_STEP + CHAMPLOO_MOST_STEPS,
	};
	enum ChamplooButton : s32
	{
		CHAMPLOO_START,
		CHAMPLOO_SQUARE,
		CHAMPLOO_TRIANGLE,
		CHAMPLOO_CIRCLE,
		CHAMPLOO_CROSS,
	};
	static_assert(CHAMPLOO_FOES + CHAMPLOO_MOST_FOES <= POINT_COUNT);

	/// What Points holds in Batman Begins. Shares are in thousandths, and -1 while the game does not show the bar.
	inline constexpr u32 BEGINS_NAME_SIZE = 8;
	enum BeginsValue : u32
	{
		BEGINS_HEALTH, // the segments of the bat that are full, of seven
		BEGINS_PART, // the one after them: 0 is dark, 1 red, 2 orange and 3 yellow
		BEGINS_HURT, // the red glow around it
		BEGINS_FOE, // 1 while there is one, for the next four and the name
		BEGINS_WEAPON, // from 1: fists, pistol, knife, bat, sword and crowbar
		BEGINS_HEART,
		BEGINS_HEART_COLOUR, // ARGB
		BEGINS_FOE_HEALTH,
		BEGINS_REPUTATION,
		BEGINS_FEAR,
		BEGINS_FEAR_COLOUR, // red, orange or yellow
		BEGINS_WEAKNESS,
		BEGINS_NAME, // four letters to a value, the first lowest, with a 0 after the last
	};

	/// What Points holds in Sonic Heroes. Shares are in thousandths. The heroes are in the order speed, power, flight.
	enum HeroesValue : u32
	{
		HEROES_SCORE,
		HEROES_TIME, // in hundredths of a second
		HEROES_RINGS,
		HEROES_BLAST, // what the gauge does now, a HeroesBlast
		HEROES_CHARGE, // how much of it is full
		HEROES_LEADER, // the hero in front
		HEROES_LEVEL, // of each of the three, up to 3
		HEROES_BLOCKED = HEROES_LEVEL + 3, // a bit for each hero that cannot take the lead now
		HEROES_FLIGHT, // what is left of the flight, or -1 without its meter
	};

	enum HeroesBlast : s32
	{
		HEROES_CHARGING,
		HEROES_READY,
		HEROES_BURNING,
	};

	/// What Points holds in Sonic Unleashed. Shares are in thousandths, times in thousandths of a second and turns in tenths of a
	/// degree, clockwise. East and North are where he is on the picture "floor", from its middle to the right and down, and MapSide is
	/// how far that goes from there to each side, all in hundredths of the map's unit. Turned is how far the game turns it, also in
	/// tenths of a degree.
	enum UnleashedValue : u32
	{
		UNLEASHED_PARTS, // what the game shows now, an UnleashedPart each
		UNLEASHED_TIME, // what is left in a mission, otherwise what has passed
		UNLEASHED_TARGET_TIME,
		UNLEASHED_MEDAL, // the one for that time: 0 to 2 for S, A and B, and 3 when they are gone
		UNLEASHED_LIFE_COUNT,
		UNLEASHED_COUNT, // what a mission has him gather, and how much he needs
		UNLEASHED_GOAL,
		UNLEASHED_RINGS,
		UNLEASHED_CELLS, // the parts of the boost gauge
		UNLEASHED_ENERGY,
		UNLEASHED_VITAL, // the Werehog's health
		UNLEASHED_RAGE, // the gauge below it
		UNLEASHED_SUNS,
		UNLEASHED_MOONS,
		UNLEASHED_RING_TURN,
		UNLEASHED_ARROW_TURN,
	};

	enum UnleashedPart : s32
	{
		UNLEASHED_CLOCK = 1,
		UNLEASHED_TARGET = 2,
		UNLEASHED_LIVES = 4,
		UNLEASHED_MISSION = 8,
		UNLEASHED_BOOST = 0x10, // with the rings
		UNLEASHED_HEALTH = 0x20,
		UNLEASHED_MEDALS = 0x40,
		UNLEASHED_MAP = 0x80,
		UNLEASHED_HURRY = 0x100, // the clock runs down and is red
	};

	/// What Points holds in Sonic Riders: Zero Gravity. Shares are in thousandths.
	inline constexpr u32 RIDERS_GEAR_PARTS = 3, RIDERS_RACERS = 8, RIDERS_CHARACTERS = 18;
	inline constexpr s32 RIDERS_HEAD_FROM = 1000;
	enum RidersValue : u32
	{
		RIDERS_PARTS, // what the game shows now, a RidersPart each
		RIDERS_TIME, // in hundredths of a second
		RIDERS_SPEED,
		RIDERS_GRAVITY, // the gauge, and where it still goes down from
		RIDERS_GRAVITY_BEFORE,
		RIDERS_RINGS,
		RIDERS_MOST_RINGS,
		RIDERS_PLACE, // from 1, or 0 without one
		RIDERS_LAP,
		RIDERS_LAPS, // 0 where the game shows none
		RIDERS_GEAR, // the parts: the number of its picture from 1, and one of the looks below
		RIDERS_HEADS = RIDERS_GEAR + RIDERS_GEAR_PARTS, // who from 1 (from bit 24), and where on the picture "course" in tenths of
		// its pixels, across (from bit 12) and down, both RIDERS_HEAD_FROM more
	};

	enum RidersPart : s32
	{
		RIDERS_HAS_SPEED = 1,
		RIDERS_HAS_MAP = 2,
	};

	enum RidersLook : u32
	{
		RIDERS_READY = 0x100, // he has the rings for it
		RIDERS_USED = 0x200,
	};

	/// What Points holds in Spider-Man, the game of the first film. Shares are in thousandths.
	inline constexpr u32 SPIDER_2002_CELLS = 24, SPIDER_2002_FOES = 3;
	enum Spider2002Value : u32
	{
		SPIDER_2002_PARTS, // what the game shows now, a Spider2002Part each
		SPIDER_2002_HEALTH,
		SPIDER_2002_FLASH, // how far the health has turned yellow, when little is left
		SPIDER_2002_WEB,
		SPIDER_2002_ANGLE, // the goal from where the camera looks, in tenths of a degree clockwise, or -1
		SPIDER_2002_CELL, // of the altimeter, from the top: his own and the goal's
		SPIDER_2002_GOAL_CELL,
		SPIDER_2002_TIME, // in tenths of a second
		SPIDER_2002_TIME_COLOUR,
		SPIDER_2002_COUNT, // of what the sign shows, or -1
		SPIDER_2002_CHASE, // how close he is to the one he is after, or -1
		SPIDER_2002_KEYS, // the letters from bit 0, and those he has from bit 4
		SPIDER_2002_FOES_FIRST, // a Spider2002FoeValue each, for foes and for those he looks after
	};

	enum Spider2002Part : s32
	{
		SPIDER_2002_HAS_HERO = 1, // with health and web
		SPIDER_2002_IS_DARK = 2, // he is hidden in the shade
		SPIDER_2002_HAS_COMPASS = 4,
		SPIDER_2002_IS_THERE = 8, // the compass glows
		SPIDER_2002_HAS_ALTIMETER = 0x10,
		SPIDER_2002_HAS_CLOCK = 0x20,
		SPIDER_2002_HAS_COUNT = 0x40,
	};

	enum Spider2002FoeValue : u32
	{
		SPIDER_2002_FOE_LOOK, // 0, or a Spider2002FoeLook each
		SPIDER_2002_FOE_HEALTH,
		SPIDER_2002_FOE_EXTRA, // what he has besides, such as his glider
		SPIDER_2002_FOE_VALUES,
	};

	enum Spider2002FoeLook : s32
	{
		SPIDER_2002_FOE_SHOWN = 1,
		SPIDER_2002_FOE_LEFT = 2, // on Spider-Man's side
		SPIDER_2002_FOE_SHIELD = 4, // half of the bar is SPIDER_2002_FOE_EXTRA
	};

	/// What Points holds in Everybody's Golf 4.
	inline constexpr u32 EVERYBODYS_GOLF_PLAYERS = 2, EVERYBODYS_GOLF_CLUBS = 14, EVERYBODYS_GOLF_PUTTER = 13;
	enum EverybodysGolfValue : u32
	{
		EVERYBODYS_GOLF_PARTS, // what the game shows now, a EverybodysGolfPart each
		EVERYBODYS_GOLF_HOLE,
		EVERYBODYS_GOLF_PAR,
		EVERYBODYS_GOLF_HANDICAP, // of the hole, or 0
		EVERYBODYS_GOLF_LENGTH, // in yards
		EVERYBODYS_GOLF_WIND, // in metres a second
		EVERYBODYS_GOLF_WIND_ANGLE, // where it blows to on the screen, in tenths of a degree clockwise from ahead
		EVERYBODYS_GOLF_HEIGHT, // the game's own text of up to 8 letters, in two values
		EVERYBODYS_GOLF_CLUB = EVERYBODYS_GOLF_HEIGHT + 2, // from the 1 wood on, with EVERYBODYS_GOLF_PUTTER last
		EVERYBODYS_GOLF_RANGE, // in yards, or in metres (US: feet) for the putter
		EVERYBODYS_GOLF_LEFT, // to the hole, in a EverybodysGolfUnit
		EVERYBODYS_GOLF_LEFT_UNIT,
		EVERYBODYS_GOLF_FLIGHT, // how far the ball has come, in hundredths of a yard, or of a metre (US: foot) for the putter
		EVERYBODYS_GOLF_PLAYERS_FIRST, // a EverybodysGolfPlayerValue each
	};

	enum EverybodysGolfPart : s32
	{
		EVERYBODYS_GOLF_HAS_HOLE = 1,
		EVERYBODYS_GOLF_HAS_HEIGHT = 2,
		EVERYBODYS_GOLF_HAS_WIND = 4,
		EVERYBODYS_GOLF_WIND_IS_SECRET = 8, // the game has a question mark for its speed
		EVERYBODYS_GOLF_HAS_CLUB = 0x10,
		EVERYBODYS_GOLF_HAS_LEFT = 0x20,
		EVERYBODYS_GOLF_HAS_FLIGHT = 0x40,
		EVERYBODYS_GOLF_HAS_PLAYERS = 0x80,
	};

	enum EverybodysGolfUnit : s32
	{
		EVERYBODYS_GOLF_YARDS,
		EVERYBODYS_GOLF_YARD_TENTHS,
		EVERYBODYS_GOLF_METRES,
		EVERYBODYS_GOLF_METRE_TENTHS,
		EVERYBODYS_GOLF_CENTIMETRES,
		EVERYBODYS_GOLF_FEET,
		EVERYBODYS_GOLF_FOOT_TENTHS,
	};

	enum EverybodysGolfPlayerValue : u32
	{
		EVERYBODYS_GOLF_LOOK, // 0, or a EverybodysGolfLook each
		EVERYBODYS_GOLF_SCORE, // the holes he is up in a match, or the strokes above par
		EVERYBODYS_GOLF_STROKES, // on this hole, with the one he is about to play, or 0
		EVERYBODYS_GOLF_POINTS,
		EVERYBODYS_GOLF_RANK, // in a tournament, or 0
		EVERYBODYS_GOLF_PLAYER_VALUES,
	};

	enum EverybodysGolfLook : s32
	{
		EVERYBODYS_GOLF_IS_SHOWN = 1,
		EVERYBODYS_GOLF_IS_NOW = 2, // it is his turn
		EVERYBODYS_GOLF_IS_IN = 4, // he is done with the hole
		EVERYBODYS_GOLF_IS_MATCH = 8,
		EVERYBODYS_GOLF_HAS_POINTS = 0x10,
	};

	/// What Points holds in The Sopranos. The bars are in thousandths.
	enum SopranosValue : u32
	{
		SOPRANOS_HEALTH,
		SOPRANOS_HEALTH_FLASHES, // this moment, as it does when there is little of it
		SOPRANOS_RESPECT,
		SOPRANOS_RESPECT_FLASHES,
		SOPRANOS_STARS,
		SOPRANOS_HAS_GUN,
		SOPRANOS_ROUNDS, // or -1 when the game says nothing of them
		SOPRANOS_FOE, // or -1 without one
		SOPRANOS_FOE_FLASHES,
		SOPRANOS_MONEY,
	};

	/// What Points holds in Manhunt 2.
	enum ManhuntValue : u32
	{
		MANHUNT_SHOWS_BAR,
		MANHUNT_SHOWS_RADAR,
		MANHUNT_HEALTH, // in thousandths
		MANHUNT_LOOK, // of the bar: 1 while he is hunted and 2 while he is hidden
		MANHUNT_SLOT, // from 1 on, where the weapon in his hand belongs, or 0 without one
		MANHUNT_HAS_ROUNDS,
		MANHUNT_LOADED,
		MANHUNT_SPARE,
	};

	/// What Crowd holds there, two numbers for each mark on the radar: its place in ten thousandths of the radius from the middle,
	/// and from the lowest bits on 4 bits of shape, 5 of colour, 8 of light, and the degrees it is turned by. A noise has the tenths
	/// of a metre to its edge there instead.
	inline constexpr u32 MANHUNT_MARK_SIZE = 2, MANHUNT_COLOURS = 26;
	enum ManhuntShape : u32
	{
		MANHUNT_ARROW,
		MANHUNT_ABOVE,
		MANHUNT_BELOW,
		MANHUNT_DOT,
		MANHUNT_SMALL_DOT,
		MANHUNT_SQUARE,
		MANHUNT_SMALL_SQUARE,
		MANHUNT_SKULL,
		MANHUNT_COPTER,
		MANHUNT_NOISE,
	};

	/// What Points holds in Ape Escape 2.
	inline constexpr u32 APE_ESCAPE_BUTTONS = 4, APE_ESCAPE_GADGET_KINDS = 12, APE_ESCAPE_COOKIES = 5, APE_ESCAPE_FACES = 15;
	enum ApeEscapeValue : u32
	{
		APE_ESCAPE_HAS_COOKIES, // not in the training
		APE_ESCAPE_COOKIES_WHOLE,
		APE_ESCAPE_COOKIE_BROKEN, // whether the next one is there as well, but broken
		APE_ESCAPE_GADGET, // by the triangle, the circle, the cross and the square: from 1 on, or 0 for none
		APE_ESCAPE_HAND = APE_ESCAPE_GADGET + APE_ESCAPE_BUTTONS, // the button whose gadget is in hand
		APE_ESCAPE_JACKET, // which of the two jackets stands for his lives
		APE_ESCAPE_LIVES,
		APE_ESCAPE_COINS,
		APE_ESCAPE_LEFT, // the monkeys to catch, or 0 in a place without any
		APE_ESCAPE_FACE, // whose faces they have, from the game's own list
	};

	/// In God Hand Points holds the numbers of the player's own moves instead, -1 where there is none: up to HAND_CHAIN that
	/// follow each other on square, and then one for each of triangle, cross, and back with square, triangle and cross. The
	/// picture "moves" has their names. From HAND_WHEEL on come the HAND_WHEEL_SIZE places of the wheel, with the number of
	/// the move in the lowest 8 bits and the orbs it takes above them.
	inline constexpr u32 HAND_CHAIN = 6;
	inline constexpr u32 HAND_LISTS = 6;
	inline constexpr u32 HAND_WHEEL = HAND_CHAIN + HAND_LISTS - 1;
	inline constexpr u32 HAND_WHEEL_SIZE = 10;
	inline constexpr u32 HAND_LEVELS = 4;
	inline constexpr u32 HAND_NAME = 24; // the characters of a name in ASCII, with a 0 after the last

	/// From HAND_MARKS on come the Nearby marks of the radar, a value each: how far it is to the right of him (from bit 21) and
	/// ahead of him (from bit 10), both signed numbers of 11 bits in thousandths of the radar's radius, how strongly
	/// the game draws it (from bit 4, at most 63: weaker for one much higher up or lower down than he) and the game's number for
	/// its picture, or HAND_RIM or HAND_GOAL_RIM for one that is farther away than the radar goes, where only its direction counts.
	inline constexpr u32 HAND_MARKS = HAND_WHEEL + HAND_WHEEL_SIZE;
	inline constexpr u32 HAND_MOST_MARKS = POINT_COUNT - HAND_MARKS;
	inline constexpr u32 HAND_RIM = 8, HAND_GOAL_RIM = 9;

	/// In Black Points holds up to BLACK_WEAPONS weapons first, Weapons of them, in the order he carries them. Each has
	/// BLACK_WEAPON_SIZE values: the rounds in it (high half) and at most, the rounds he carries for it (high half) and a bit
	/// for each thing it has, and its name. Then come texts of the game, in the player's language, and counts, from these
	/// places on. The texts are in UTF-8, four bytes to a value with the first lowest and zeros after the last.
	inline constexpr u32 BLACK_WEAPONS = 2;
	inline constexpr u32 BLACK_WEAPON_SIZE = 7;
	inline constexpr u32 BLACK_FIRE_MODE = BLACK_WEAPONS * BLACK_WEAPON_SIZE; // of the weapon in hand, when it has several
	inline constexpr u32 BLACK_ROUNDS = BLACK_FIRE_MODE + 7; // what the rounds in it are called
	inline constexpr u32 BLACK_OBJECTIVE = BLACK_ROUNDS + 6; // the primary objective he is at, or that there is none
	inline constexpr u32 BLACK_LEVEL = BLACK_OBJECTIVE + 16;
	inline constexpr u32 BLACK_DIFFICULTY = BLACK_LEVEL + 8;
	inline constexpr u32 BLACK_COUNTS = BLACK_DIFFICULTY + 6; // of each kind of secondary objective: achieved (high half) and all
	inline constexpr u32 BLACK_KINDS = 5; // destruction, blackmail, intel, recon and armament
	/// How much of the primary objective is done (high half) and all of it, 0 where it has no parts, or -1 without an objective.
	inline constexpr u32 BLACK_PARTS = BLACK_COUNTS + BLACK_KINDS;
	inline constexpr u32 BLACK_SWITCHES = 1; // whether it can fire in several ways
	inline constexpr u32 BLACK_HAS_SUPPRESSOR = 2;
	inline constexpr u32 BLACK_SUPPRESSED = 4;
	inline constexpr u32 BLACK_KIND_SHIFT = 8; // from this bit on, the kind of weapon, whose picture is "weapon" and that number
	inline constexpr s32 BLACK_MOST_PACKS = 3; // that he can carry

	/// In Shaolin Monks Points holds these for each of the players, the first one's first.
	enum MonksFighter : u32
	{
		MONKS_WHO, // 0 Liu Kang, 1 Kung Lao, 2 Sub-Zero, 3 Scorpion
		MONKS_HAS, // the level of each kind of special move, from 0, 4 bits each, and from MONKS_COMBO_BIT on a bit for each combo
		MONKS_FOUND, // a bit for each fatality
		MONKS_ENERGY, // of 100
		MONKS_RAGE, // for fatalities: MONKS_FULL_PART for each part that is full
		MONKS_RAGE_PARTS, // how many parts he can fill, at most MONKS_PARTS
		MONKS_EXPERIENCE, // what he can spend on moves
		MONKS_BEST_COMBO,
		MONKS_ON_MAP, // whether he has a place on the map. It is in hundredths of the map's pixels from its centre
		MONKS_EAST,
		MONKS_NORTH,
		MONKS_FACING, // degrees clockwise from the map's top
		MONKS_FIGHTER_SIZE,
	};
	inline constexpr u32 MONKS_FIGHTERS = 2, MONKS_SPECIALS = 4, MONKS_COMBO_BIT = 16;
	inline constexpr s32 MONKS_FULL_PART = 400;
	inline constexpr u32 MONKS_PARTS = 3;

	/// From MONKS_MARKS on come the Nearby icons of the game's map, a value each: the kind of the icon, one of
	/// MONKS_MARK_KINDS in the game's order, in the highest four bits, and then its place as above, two signed numbers of 14 bits.
	inline constexpr u32 MONKS_MARKS = MONKS_FIGHTERS * MONKS_FIGHTER_SIZE;
	inline constexpr u32 MONKS_MOST_MARKS = 32, MONKS_MARK_KINDS = 4;

	enum class MonksKind : u32
	{
		Special,
		Combo,
		Fatality,
	};

	/// The picture "moves" has a row for each move of every character. Its name and the buttons are the texts of the game's menu,
	/// where the game has some characters for the pictures of buttons.
	struct MonksMove
	{
		/// From the lowest bit on, 4 bits each: MONKS_WHO, the MonksKind, which kind of special move, and its level from 0, or the
		/// bit of the combo or the fatality. In the upper half what it costs.
		u32 what;
		char name[24];
		char buttons[36];
	};

	/// In Devil May Cry 3 Points holds the two weapons for melee and the two guns he has with him: the weapon's number in the
	/// game in the lowest bits, its level and whether it is the one in hand, or -1 for none. Then come DEVIL_ITEMS counts: of
	/// large and small vital stars, devil stars, holy water and yellow orbs. From DEVIL_MOVES on it has a value for
	/// each of Moves and then for each of StyleMoves: the number of the move's description in the game, and which of the
	/// game's pictures has its name, and in which row.
	inline constexpr u32 DEVIL_ARMS = 4, DEVIL_ITEMS = 5, DEVIL_MOVES = DEVIL_ARMS + DEVIL_ITEMS;
	inline constexpr u32 DEVIL_ARM_LEVEL = 8, DEVIL_IN_HAND = 1 << 16;
	inline constexpr u32 DEVIL_SHEET = 16, DEVIL_CELL = 24;
	/// In the Special Edition one can play as Vergil. His weapons are these for melee and the swords he throws, all with him at once, and his
	/// moves have the numbers of others of Dante, so this much is added to them.
	inline constexpr u32 DEVIL_VERGILS_ARMS = 10, DEVIL_VERGILS_NUMBERS = 1000;

	/// What the player does with a button in Devil May Cry 3, in the order of Controls.
	enum class DevilControl : u32
	{
		Melee,
		Style,
		Jump,
		Gun,
		LockOn,
		DevilTrigger,
		OtherGun,
		OtherMelee,
	};

	/// The kinds of races of WipEout Fusion that differ in their gauges, in the game's own numbers.
	enum class WipeoutEvent : s32
	{
		Arcade = 1,
		TimeTrial = 2,
		Challenge = 3,
		League = 4,
		Zone = 9,
	};

	/// What it takes to win a challenge of WipEout Fusion.
	enum class WipeoutAim : s32
	{
		None,
		Place, // at least this place
		LapTime, // a lap in this time
		Ships, // this many ships destroyed
		Win, // before the only rival
		Laps, // this many laps, in a race without a last one
		Time, // done within this time, and LapTime is that of the challenge
	};

	/// In WipEout Fusion Points holds these for each of Nearby ships, the player's first, and from WIPEOUT_LAPS on the times of the first
	/// laps, or NO_TIME for one that is not over. The game has no places for more, but the time of the last lap is in LastLap.
	enum WipeoutShip : u32
	{
		WIPEOUT_EAST, // in tenths of the game's unit, about a decimetre
		WIPEOUT_NORTH,
		WIPEOUT_WHO, // the place in the race in the lowest 8 bits, the pilot in the next, and WIPEOUT_OUT
		WIPEOUT_SHIP_SIZE,
	};
	inline constexpr s32 WIPEOUT_OUT = 1 << 16; // it was wrecked
	inline constexpr u32 WIPEOUT_LAPS = 48, WIPEOUT_MOST_LAPS = 3;

	/// The picture "shapes" has the flat shapes of the game's display, a row for each corner: the number of the shape, that of the piece, and
	/// the place across and down. The gauges for speed and shield are WIPEOUT_GAUGE lines across, each with its two ends. The icon of a
	/// weapon has the number WIPEOUT_ICONS and up, and each of its pieces is a polygon.
	inline constexpr u32 WIPEOUT_GAUGE = 101;
	inline constexpr int WIPEOUT_SPEED_SHAPE = 0, WIPEOUT_SHIELD_SHAPE = 1, WIPEOUT_ICONS = 2;

	/// Where an armored core carries a weapon, in the game's own numbers.
	enum class Mount : s32
	{
		RightArm,
		LeftBack,
		RightBack,
		Inside,
		BothBacks,
		LeftArm,
		BothArms,
	};

	// In Rogue Galaxy Points holds the party, the name of the place and the marks on the game's map instead. East and North
	// are there in fractions of the map's cells, from its middle, and Selected is the one the player controls, as in ROGUE_WHO.

	/// What Points holds for each of the party, one after the other.
	enum RogueMember : u32
	{
		ROGUE_WHO, // from 1 in the game's own order of its characters, or 0 when nobody is there
		ROGUE_LEVEL,
		ROGUE_HEALTH,
		ROGUE_HEALTH_CAP,
		ROGUE_ABILITY, // the points that abilities cost
		ROGUE_ABILITY_CAP,
		ROGUE_EXPERIENCE, // since the last level
		ROGUE_NEEDED, // from the last level to the next
		ROGUE_ACTION, // up to ROGUE_FULL_ACTION
		ROGUE_MEMBER_SIZE,
	};
	inline constexpr u32 ROGUE_PARTY = 3;
	inline constexpr s32 ROGUE_FULL_ACTION = 1000;
	inline constexpr s32 ROGUE_MOST_LEVEL = 99;

	/// The place's name, four characters to a value with the first lowest and zeros after the last.
	inline constexpr u32 ROGUE_NAME = ROGUE_PARTY * ROGUE_MEMBER_SIZE;
	inline constexpr u32 ROGUE_NAME_SIZE = 10;

	/// Nearby marks, a value each: the RogueMark in the four highest bits, then two signed numbers of 14 bits, how far it is
	/// to the east and to the north of the map's middle. A cell of the map has ROGUE_CELL of these.
	inline constexpr u32 ROGUE_MARKS = ROGUE_NAME + ROGUE_NAME_SIZE;
	inline constexpr s32 ROGUE_CELL = 50;

	enum class RogueMark : u32
	{
		Goal,
		Transporter,
		NewTransporter, // one that was not used yet
		Door,
	};

	// In Final Fantasy X Points holds this for each of Members characters, the ones who fight first, and then what a fight or the
	// place has. Selected is the one whose command is being chosen, or -1. East and North are his place on the floor in the
	// unit of the picture "floor", and Facing is where he looks on it. Scene stands for the floor, or is 0 without a map.
	enum FantasyMember : u32
	{
		FANTASY_NAME, // FANTASY_NAME_SIZE * 4 characters in Latin-1, four to a value with the first lowest
		FANTASY_HEALTH = 2, // with the overdrive in percent from bit 17, the sphere levels from bit 24 and FANTASY_FRONT
		FANTASY_HEALTH_CAP, // with the bits of the FantasyEffect from Scan on from bit 17
		FANTASY_MAGIC, // left (high half) and at most (low half)
		FANTASY_STATES, // a bit for each FantasyEffect before Scan, and from bit 25 whose face it is
		FANTASY_MEMBER_SIZE,
	};
	inline constexpr u32 FANTASY_NAME_SIZE = 2;
	inline constexpr u32 FANTASY_PARTY = 7;
	inline constexpr s32 FANTASY_MOST_HEALTH = 99999, FANTASY_MOST_MAGIC = 9999;

	/// Whose face a character has, from 1: the seven of the party in the game's own order, a guest, and the ten aeons, for
	/// which the game has one picture. Then comes the one it shows of Rikku until the party knows her.
	inline constexpr u32 FANTASY_CHARACTERS = 18, FANTASY_RIKKU = 7, FANTASY_MASKED = 19;

	/// Set for a character who fights now.
	inline constexpr u32 FANTASY_FRONT = 1u << 31;

	/// What can be the matter with a character, in the game's own order. Its fight has them in three groups.
	enum class FantasyEffect : u32
	{
		Down,
		Zombie,
		Petrified,
		Poison,
		PowerBreak,
		MagicBreak,
		ArmorBreak,
		MentalBreak,
		Confused,
		Berserk,
		Provoked,
		Threatened,
		Sleep, // from here on for some turns only
		Silence,
		Darkness,
		Shell,
		Protect,
		Reflect,
		NulTide,
		NulBlaze,
		NulShock,
		NulFrost,
		Regen,
		Haste,
		Slow,
		Scan, // from here on what the third group has
		DistilPower,
		DistilMana,
		DistilSpeed,
		Nameless, // the game has nothing here
		DistilAbility,
		Shield,
		Boost,
		Eject,
		AutoLife,
		Curse,
		Defend,
		Guard,
		Sentinel,
		Doom,
	};
	inline constexpr u32 FANTASY_STATE_COUNT = static_cast<u32>(FantasyEffect::Scan);

	/// Outside a fight, the name of the place, like that of a character, and then Nearby marks of the game's small map. A mark
	/// has its colour in the four highest bits, the number of one in the game's own list, then its FantasyMark in two, and then
	/// its place in two signed numbers of 13 bits, to the east and to the north, in units of FANTASY_MARK_UNIT.
	inline constexpr u32 FANTASY_REST = FANTASY_PARTY * FANTASY_MEMBER_SIZE;
	inline constexpr u32 FANTASY_PLACE_SIZE = 8;
	inline constexpr u32 FANTASY_MARKS = FANTASY_REST + FANTASY_PLACE_SIZE;
	inline constexpr s32 FANTASY_MARK_UNIT = 8;

	enum class FantasyMark : u32
	{
		Square,
		Disc,
		Goal, // waits on the rim of the map when it is farther away
	};

	/// In a fight, two turns to a value with the earlier one in the lower half, FANTASY_TURNS in all: 0 for none, whose face it
	/// is, or FANTASY_ENEMY with what the game has on its mark for this enemy: a FantasyBadge (from bit 8), the number on it
	/// (from bit 4, 0 is A or 1) and which of the names after the turns it has (FANTASY_NAMELESS for none of them). A name can be
	/// empty: International in Japanese has names in letters that the reader does not know.
	inline constexpr u32 FANTASY_TURNS = 12;
	inline constexpr u32 FANTASY_ENEMY = 1 << 15;
	inline constexpr u32 FANTASY_NAMELESS = 15;
	inline constexpr u32 FANTASY_FOES = FANTASY_REST + FANTASY_TURNS / 2;
	inline constexpr u32 FANTASY_FOE_COUNT = 4;
	inline constexpr u32 FANTASY_FOE_SIZE = 4;

	enum class FantasyBadge : u32
	{
		Plain,
		Letter, // one of several, or of any that are no boss
		Boss,
		BossPart, // with a number
		Fighter, // a human one
	};

	/// In Ace Combat 5 Points holds this first: the name of the special weapon, up to 8 characters in ASCII, four to a value with
	/// the first lowest; how far each pylon of the chosen weapon is loaded, in percent, or SKY_NO_PYLON, a byte for each of up
	/// to four, the first lowest; and the border of the mission's area, how far to the east of the radar's middle its sides
	/// are (the western one high) and how far to the north (the southern one high).
	inline constexpr u32 SKY_NAME = 0, SKY_NAME_SIZE = 2;
	inline constexpr u32 SKY_PYLONS = SKY_NAME + SKY_NAME_SIZE;
	inline constexpr u32 SKY_NO_PYLON = 0xff;
	inline constexpr u32 SKY_BORDER = SKY_PYLONS + 1;

	/// Then there are Nearby marks, a value each: how far it is to the right of the middle (from bit 21) and above it (from bit
	/// 10), both signed numbers of 11 bits, its SkyMark (from bit 7), its direction in 16ths of a turn clockwise from up (from
	/// bit 3; for a Frame and for one that is Beyond, its SkyMark), and a bit each for what stands on the ground, for the chosen target and for a target of
	/// the mission. These places and those of the border are in tenths of a pixel of the game's own radar. The player is in the
	/// middle and faces up, but the held map has north up, and MapEast and MapNorth in the middle.
	/// After the marks there are Rings values, a circle each: its middle in the same bits as that of a mark, and its radius (from
	/// bit 0, without a sign), all three in whole pixels. On the radar the game has another scale for them than for the marks:
	/// there Reach is SKY_RINGS of these long, and to the side it squeezes them until that many reach its edge.
	inline constexpr u32 SKY_MARKS = SKY_BORDER + 2;
	inline constexpr s32 SKY_GROUND = 4, SKY_CHOSEN = 2, SKY_GOAL = 1;

	/// The game's radar in these tenths: what Reach is long, how far it shows to each side, ahead and behind, and then half a
	/// side of its map.
	inline constexpr s32 SKY_REACH = 760, SKY_SIDE = 520, SKY_AHEAD = 800, SKY_BEHIND = 480, SKY_MAP = 870, SKY_RINGS = 640;

	/// A border that is as far or farther.
	inline constexpr s32 SKY_FAR = 30000;

	enum class SkyMark : u32
	{
		Foe,
		HurtFoe,
		BrokenFoe, // with hardly anything left
		Friend,
		Wingman, // or somebody who takes no side
		Frame, // around a machine that the game wants to be seen, or around a place to keep to
		Missile,
		Beyond, // on the rim, for a foe farther away
	};

	enum class WingOrder : s32
	{
		None,
		Attack,
		Cover,
		Disperse,
		SpecialWeapons = 4, // may be used, on top of the others
	};

	/// The game has a bit for each of its messages, and these are the warnings among them.
	enum SkyWarning : s32
	{
		SKY_MISSILE = 1,
		SKY_WARNING = 1 << 1,
		SKY_CAUTION = 1 << 2,
		SKY_STALL = 1 << 16,
		SKY_PULL_UP = 1 << 20,
	};

	/// In Need for Speed Points holds markers like those of a city, with one of these in the lowest bits instead of an icon
	/// or a form. East, North and the places of the markers are in parts of the map's width from its middle there, of which
	/// it has ROAD_MAP, whatever the size of its picture.
	inline constexpr float ROAD_MAP = 51200;

	enum class RoadMark : u32
	{
		Rival,
		Showcase,
		SafeHouse,
		CarLot,
		Paint,
		Body,
		Audio,
		Performance,
		Circuit,
		Sprint,
		Drag,
		Drift,
		StreetX,
		League,
		OffRoad,
		Knockout,
		Tollbooth,
		SpeedTrap,
		Blacklist, // a race against the one who is next on it
		HidingPlace,
		PursuitBreaker,
		Camera,
		Checkpoint,
		Shop,
		Police,
		Helicopter,
		Start,
		Finish,
		Roadblock,
	};

	/// From MILESTONE_AT on, while there is a chase in Most Wanted, it holds this many values for each of Milestones things to reach
	/// in it: a RoadMilestone, with ROAD_DONE when it is reached; how far he is, or for Evasion what is left; and how far he has to
	/// get. Times are in milliseconds.
	inline constexpr u32 MILESTONE_SIZE = 3;
	inline constexpr u32 MILESTONE_ROWS = 4;
	inline constexpr u32 MILESTONE_AT = POINT_COUNT - MILESTONE_SIZE * MILESTONE_ROWS;

	enum class RoadMilestone : u32
	{
		SpikeStrips,
		Length,
		Evasion,
		Bounty,
		CopsWrecked,
		CostToState,
		Roadblocks,
		CopsDamaged,
		Infractions,
	};

	enum RoadChase : s32
	{
		ROAD_NO_CHASE,
		ROAD_CHASE,
		ROAD_COOLDOWN, // they have lost sight of him
	};

	/// Set for the marker the game leads the player to, and for a race he has won.
	inline constexpr u32 ROAD_GOAL = 0x40;
	inline constexpr u32 ROAD_DONE = 0x20;

	/// From BOARD_AT on it holds this many values for each of Board cars in a race, the first one first: the driver's name, up to
	/// BOARD_NAME characters in ASCII, four to a value with the first lowest; how far he is behind the player,
	/// less than 0 when ahead, or BOARD_NO_GAP; and whether he is the player. In Underground 2 the gap is in milliseconds, in Most
	/// Wanted in the game's own units of length: metres, or feet with Miles. Undercover has no table, and Board is how many of the
	/// names make up the message of what he has just done well.
	inline constexpr u32 BOARD_AT = 28;
	inline constexpr u32 BOARD_SIZE = 6;
	inline constexpr s32 BOARD_ROWS = 6;
	inline constexpr u32 BOARD_NAME = 16, BOARD_GAP = 4, BOARD_OWN = 5;
	inline constexpr s32 BOARD_CREW = 2; // in place of 1 for the player, for one of his crew
	inline constexpr s32 BOARD_NO_GAP = INT32_MIN;
	static_assert(BOARD_AT + BOARD_ROWS * BOARD_SIZE <= POINT_COUNT);

	/// Where the game's map has an arrow for each car and names for its courses, there are fewer markers. From HEADING_AT on follow
	/// where each of the markers heads, like Facing or -1, and before the table the name of the course, in ASCII, four characters to a
	/// value with the first lowest, up to a 0.
	inline constexpr u32 HEADING_AT = 14, HEADING_COUNT = HEADING_AT / MARKER_SIZE;
	inline constexpr u32 COURSE_AT = HEADING_AT + HEADING_COUNT, COURSE_SIZE = BOARD_AT - COURSE_AT;

	/// Outside of a race it holds the Route from ROUTE_AT on, a place in each value like those of the markers.
	inline constexpr u32 ROUTE_AT = 36;
	inline constexpr u32 ROUTE_COUNT = POINT_COUNT - ROUTE_AT;

	/// In Dirge of Cerberus Points holds DIRGE_GUN_SIZE values for each gun first. After his own three there is one that he only
	/// has for a while, like that of a turret, and it is empty unless Selected says that it is in his hands. An item is the number
	/// of its row in the picture "items", from 1, or 0 for none. The first two values have the items in the gun's slots, three each
	/// of 10 bits with the first low: the frame, the barrel, the scope, the option, the accessory and the ammunition. Then there
	/// are the rounds in the gun (high, or -1 when nobody counts them) and how many it holds (low), and what is left for it (high,
	/// or -1 when that never ends) with the form of its barrel (from bit 4) and of its frame (from bit 0) on the game's display.
	inline constexpr u32 DIRGE_OWN_GUNS = 3;
	inline constexpr u32 DIRGE_GUNS = DIRGE_OWN_GUNS + 1;
	inline constexpr u32 DIRGE_GUN_SIZE = 4;
	inline constexpr u32 DIRGE_SLOTS = 6;

	/// Then come Nearby marks of the map: what kind the game has them as (from bit 28), and the place (east from bit 14, north from
	/// bit 0, signed numbers of 14 bits) in the unit of East and North.
	inline constexpr u32 DIRGE_MARKS_AT = DIRGE_GUNS * DIRGE_GUN_SIZE;
	inline constexpr u32 DIRGE_MARKS = 8;

	/// Tasks things that the game counts, a value each: the number of its row in the picture "tasks" (from bit 24), how many there
	/// are (from bit 12) and how many there can be (from bit 0).
	inline constexpr u32 DIRGE_TASKS_AT = DIRGE_MARKS_AT + DIRGE_MARKS;
	inline constexpr u32 DIRGE_TASKS = 4;

	/// The rest is BagRows rows of the bag: how many he has (high), whether the thing is fitted to a gun, and the item.
	inline constexpr u32 DIRGE_ROWS_AT = DIRGE_TASKS_AT + DIRGE_TASKS;
	inline constexpr u32 DIRGE_ROWS = POINT_COUNT - DIRGE_ROWS_AT;
	inline constexpr s32 DIRGE_FITTED = 0x8000;

	/// The number of a map is made of the area's and of its own there, which is less than this.
	inline constexpr s32 DIRGE_MAPS = 16;

	/// In Champions of Norrath Points holds the skills on the eight places of his wheel first, clockwise from the top: a byte for
	/// each with the number of its cell in the picture "skills", which has SNOW_SKILL_COLUMNS in a row, or 0. Then comes a value with two bytes for
	/// each of two buttons, the first one low: which place it casts, from 1, or 0, and which of the SNOW_BUTTON_KINDS buttons it is.
	inline constexpr u32 SNOW_SKILLS = 8;
	inline constexpr u32 SNOW_SKILL_KINDS = 62;
	inline constexpr u32 SNOW_SKILL_COLUMNS = 8;
	inline constexpr u32 SNOW_BUTTONS_AT = SNOW_SKILLS / 4;
	inline constexpr u32 SNOW_BUTTON_KINDS = 12;

	/// From SNOW_MARKS_AT on there are Nearby marks of the map: a SnowMark (from bit 28), how much of it is uncovered, up to 15 (from bit 24), and its place
	/// to the east (from bit 12) and to the north (from bit 0) in sixteenths of a cell.
	inline constexpr u32 SNOW_MARKS_AT = 4;
	inline constexpr u32 SNOW_MARKS = POINT_COUNT - SNOW_MARKS_AT;
	inline constexpr s32 SNOW_CELL = 100;

	enum class SnowMark : u32
	{
		Crystal, // where he can save
		Portal,
		Up, // ways to another area, to this side of the map
		Down,
		Left,
		Right,
		LadderUp,
		LadderDown,
	};

	/// The picture "words" has a row for his name, for the area, for what he has in his right hand and in the other one, and from
	/// SNOW_QUEST_LINE on two for each quest, its name and what there is to do.
	inline constexpr u32 SNOW_QUEST_LINE = 4;
	inline constexpr u32 SNOW_LINES = SNOW_QUEST_LINE + 2 * 4;

	/// In Dark Alliance Points holds the spells first, ALLIANCE_SPELLS_EACH to a value: the number of its cell in the picture "skills",
	/// from 1, or 0. The first part has a list of them, and the second one those on the four buttons: triangle, square, circle and
	/// cross. The picture "words" has a row more, for the name of the spell that he casts.
	inline constexpr u32 ALLIANCE_SPELLS_EACH = 4;
	inline constexpr u32 ALLIANCE_SPELL_BITS = 8;
	inline constexpr u32 ALLIANCE_SPELL_LINE = SNOW_LINES;

	/// The marks on its map. All but the first three are arrows to a side of it.
	enum class DarkAllianceMark : u32
	{
		Crystal, // where he can save
		Up,
		Down,
		North,
		South,
		West,
		East,
	};

	/// Who is played in Sly 3.
	enum class SlyThief : s32
	{
		Sly,
		Bentley,
		Murray,
		Guru,
		PandaKing,
	};

	/// In Sly 3 Points holds Nearby marks instead, at most this many, two values each: the place in the game's own unit (east
	/// high, north low), and its SlyMark. From SLY_JOB on it holds the name of the job he is on, or nothing. Then come Goals lines
	/// of SLY_LINE_SIZE values: what he has to do now, or without a job the names of the ones he can start, in the order of
	/// their marks. From SLY_GADGETS on it holds the names of the gadgets on L1, L2 and R2. All texts are in ASCII, four characters
	/// to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 SLY_MARK_COUNT = 6;
	inline constexpr u32 SLY_JOB = 2 * SLY_MARK_COUNT;
	inline constexpr u32 SLY_JOB_SIZE = 6;
	inline constexpr u32 SLY_LINES = SLY_JOB + SLY_JOB_SIZE;
	inline constexpr u32 SLY_LINE_SIZE = 9;
	inline constexpr u32 SLY_LINE_COUNT = 3;
	inline constexpr u32 SLY_GADGETS = SLY_LINES + SLY_LINE_COUNT * SLY_LINE_SIZE;
	inline constexpr u32 SLY_GADGET_SIZE = 6;

	/// What a waypoint of Sly 3 stands for.
	enum class SlyMark : u32
	{
		Safehouse,
		Job, // where one begins
		Goal, // where the job goes on
	};

	/// In Sly Cooper Points holds a value for each of the THIEF_LEVELS levels of THIEF_WORLDS worlds first, bits of ThiefLevel.
	/// Then comes one for each world, bits of ThiefWorld and how many keys (from bit 8), pages out of vaults (from bit 16) and
	/// sprints (from bit 24) he has there. At the end is what the level counts of its own, such as time that is left or how many
	/// chickens are caught: for each of the THIEF_EXTRAS a sign, the number and of how many, or 0. The sign is the letter that the game
	/// has its icon under, or THIEF_CLOCK with the time in tenths of a second, or THIEF_BOSS with what he has left of a life in
	/// percent and how many lives after that, or THIEF_HEALTH with the parts of a bar that are left, or 0 for none. Money is -1 in a level without coins.
	inline constexpr u32 THIEF_WORLDS = 5;
	inline constexpr u32 THIEF_LEVELS = 9;
	inline constexpr u32 THIEF_WORLDS_AT = THIEF_WORLDS * THIEF_LEVELS;
	inline constexpr s32 THIEF_HIDEOUT = THIEF_WORLDS + 1;
	inline constexpr int THIEF_MOVES = 7;
	inline constexpr u32 THIEF_EXTRAS_AT = THIEF_WORLDS_AT + THIEF_WORLDS;
	inline constexpr u32 THIEF_EXTRAS = 4;
	inline constexpr u32 THIEF_EXTRA_SIZE = 3;
	inline constexpr s32 THIEF_CLOCK = 'T';
	inline constexpr s32 THIEF_BOSS = 'z';
	inline constexpr s32 THIEF_HEALTH = 's';
	inline constexpr s32 THIEF_BOSS_LIVES = 4; // at most, each with a face of its own
	static_assert(THIEF_EXTRAS_AT + THIEF_EXTRAS * THIEF_EXTRA_SIZE <= POINT_COUNT);

	enum ThiefLevel : u32
	{
		THIEF_VISITED = 1, // the first four as the game has them
		THIEF_KEY = 2,
		THIEF_VAULT = 4,
		THIEF_SPRINT = 8,
		THIEF_HAS = 16, // times one of the three before: the level has one to get
		THIEF_OPEN = 256, // the game has it on its map
		THIEF_BEST = 0x10000, // times the best time of the sprint, in tenths of a second
	};

	enum ThiefWorld : u32
	{
		THIEF_KNOWN = 1, // he has been there
		THIEF_GATE = 2, // the second part of its middle level is open
	};

	/// The picture "names" has THIEF_NAME characters in ASCII for each of the worlds, then for each of the levels, and at the end for
	/// Paris and the hideout, with a 0 after the last character, and "places1" and so on a row for each part of the world's map: the
	/// levels in their order, the second part of the middle one, and the van. Each has the part's place in thousandths of the map
	/// (left, top, right, bottom) and the point where the game marks it.
	inline constexpr u32 THIEF_NAME = 24;
	inline constexpr u32 THIEF_PARTS = THIEF_LEVELS + 2;

	/// In Jak II and Jak 3 Points holds the four kinds of ammunition first, red, yellow, blue and dark: the rounds he has (high
	/// half) and at most. From JAK_TEXT on come the open missions, a line for each, in Latin-1, four characters to a value
	/// with the first lowest, up to a 0 or to the end. From JAK_MARKS on there are two values for each of Nearby marks of the
	/// game's maps: its place from the middle of the map, in sixteenths of its pixels (right high, down low), and its colour
	/// (the upper 24 bits), JAK_MARK_BEYOND and the number of the sign, six to a row. With JAK_MARK_CONE it is a guard
	/// with his field of view instead: the upper 12 bits are the colour, the 9 from bit 8 on the way he looks, like Facing, and the
	/// lower 7 how far, in pixels of the map.
	inline constexpr u32 JAK_TEXT = 4, JAK_TEXT_SIZE = 24;
	inline constexpr u32 JAK_MARKS = JAK_TEXT + JAK_TEXT_SIZE;
	inline constexpr u32 JAK_MARK_COUNT = (POINT_COUNT - JAK_MARKS) / 2;
	inline constexpr u32 JAK_MARK_CONE = 0x80;
	inline constexpr u32 JAK_MARK_BEYOND = 0x40; // it is farther away than the small map reaches, in this direction

	/// In Kingdom Hearts Points holds the name of the room first, in ASCII, four characters to a value with the first lowest. Then
	/// comes what the shortcuts on the triangle, the square and the cross cast, a row of the picture "names" each, or 0, with
	/// HEARTS_READY while there is enough magic for it.
	inline constexpr u32 HEARTS_PLACE = 0, HEARTS_PLACE_SIZE = 6;
	inline constexpr u32 HEARTS_SHORTCUTS_AT = HEARTS_PLACE + HEARTS_PLACE_SIZE, HEARTS_SHORTCUTS = 3;
	inline constexpr s32 HEARTS_READY = 0x10000;
	inline constexpr s32 HEARTS_DANGER = 0x1000; // so little health that the game's gauge turns red

	/// After them come HEARTS_MEMBER_SIZE values for each of the party, whose places have a bit in Members. An item is a row of
	/// the picture "names", HEARTS_FIRST_ITEM rows after its number, which is 0 for an empty place.
	inline constexpr u32 HEARTS_MEMBERS = HEARTS_SHORTCUTS_AT + HEARTS_SHORTCUTS;
	inline constexpr u32 HEARTS_PARTY = 3;
	inline constexpr u32 HEARTS_SLOTS = 8;
	inline constexpr s32 HEARTS_MOST = 255; // points of health or magic
	inline constexpr u32 HEARTS_FIRST_ITEM = 30;
	inline constexpr u32 HEARTS_NAMES = HEARTS_FIRST_ITEM + 256;
	enum HeartsMember : u32
	{
		HEARTS_HEALTH, // what is left in the high half, and at most
		HEARTS_MAGIC,
		HEARTS_WHO, // the number of the person, 0 for the one who is played, from bit 8 which portrait shows, HEARTS_DANGER, from bit 16 the level
		HEARTS_CHARGE, // how much of the next point of magic has come back, in degrees of the gauge
		HEARTS_NEXT, // the experience to the next level
		HEARTS_POWER, // strength in the high half, and defence
		HEARTS_WEAPON, // an item, from bit 8 how many places there are for accessories, and from bit 16 for items
		HEARTS_WORN, // the accessories, four to a value
		HEARTS_ITEMS = HEARTS_WORN + HEARTS_SLOTS / 4,
		HEARTS_MEMBER_SIZE = HEARTS_ITEMS + HEARTS_SLOTS / 4,
	};

	/// Then how many marks of each trinity the party has used, with how many there are in the low half, or 0 for one that they
	/// have not learned. Secrets counts the puppies.
	inline constexpr u32 HEARTS_TRINITIES_AT = HEARTS_MEMBERS + HEARTS_PARTY * HEARTS_MEMBER_SIZE;
	inline constexpr u32 HEARTS_TRINITIES = 5;

	/// Where the hero of Persona 4 is.
	enum P4Place : s32
	{
		P4_TOWN = 1,
		P4_DUNGEON,
		P4_FIGHT,
	};

	/// Set in Day on a Sunday and on a holiday.
	inline constexpr s32 P4_HOLIDAY = 1 << 9;

	/// In Persona 4 Points starts with this for each of Members.
	enum P4Member : u32
	{
		P4_HEALTH, // left (high half) and at most
		P4_SPIRIT, // the same for SP
		P4_STATES, // a bit for each P4State, who it is (from bit P4_WHO_SHIFT, 1 is the hero) and the level (from P4_LEVEL_SHIFT)
		P4_MEMBER_SIZE,
	};
	inline constexpr u32 P4_PARTY = 4;
	inline constexpr u32 P4_WHO_SHIFT = 21, P4_LEVEL_SHIFT = 25;

	/// What can be the matter with somebody in a fight, by the game's own bits.
	enum class P4State : u32
	{
		Dizzy,
		Rage,
		Fear,
		Silence,
		Panic,
		Poison,
		Exhaustion,
		Enervation,
		Down = 20,
	};

	/// The skills of the persona that the hero has now, two to a value with the first in the lower half, 0 for none.
	inline constexpr u32 P4_SKILLS_AT = P4_PARTY * P4_MEMBER_SIZE;
	inline constexpr u32 P4_SKILLS = 8;

	/// Then the personas that he carries, in his order: the number, the level (from bit 9) and P4_IN_USE, or 0.
	inline constexpr u32 P4_STOCK_AT = P4_SKILLS_AT + P4_SKILLS / 2;
	inline constexpr u32 P4_STOCK = 12;
	inline constexpr s32 P4_IN_USE = 1 << 16;

	/// Then the name of the place, in ASCII, four characters to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 P4_PLACE_AT = P4_STOCK_AT + P4_STOCK;
	inline constexpr u32 P4_PLACE_SIZE = 7;

	/// The rest goes by where he is. In a dungeon it starts with a bit for each cell of the floor's map that he has seen, two rows to
	/// a value with the upper one in the lower half and the left end in the lowest bit. Then come the chests on it and the shadows,
	/// two to a value, 0 for none. A place is 1 + the row and the column, both counted in parts of a cell.
	inline constexpr u32 P4_REST = P4_PLACE_AT + P4_PLACE_SIZE;
	inline constexpr u32 P4_COLUMNS = 16, P4_ROWS = 24;
	inline constexpr u32 P4_CELL_PARTS = 13;
	inline constexpr u32 P4_EXPLORED_AT = P4_REST;
	inline constexpr u32 P4_CHESTS_AT = P4_EXPLORED_AT + P4_ROWS / 2;
	inline constexpr u32 P4_CHESTS = 8;
	inline constexpr u32 P4_SHADOWS_AT = P4_CHESTS_AT + P4_CHESTS / 2;
	inline constexpr u32 P4_SHADOWS = 15;
	/// And at last, in one value, other people whom he can talk to there.
	inline constexpr u32 P4_PEOPLE_AT = P4_SHADOWS_AT + (P4_SHADOWS + 1) / 2;
	inline constexpr u32 P4_PEOPLE = 2;

	/// The numbers in the picture "cells" of its map have a bit for each side on which a cell goes on (up, left, down, right), from
	/// bit 4 on the same for its doors, but only down and right, from bit 8 on a P4Slant, and this for the stairs that he has come by.
	inline constexpr u32 P4_ENTRANCE = 1 << 11;

	/// Where a piece of the map of two by two cells goes at a slant.
	enum class P4Slant : u32
	{
		LeftDown = 1, // from the upper left cell to the right side of the lower right one
		LeftUp, // from the lower left cell to the right side of the upper right one
		UpRight, // from the top of the upper left cell to the bottom of the lower right one
		UpLeft, // from the top of the upper right cell to the bottom of the lower left one
	};

	/// In a fight it holds Nearby enemies, three values each: the number of the kind with the level (from bit 9), which is 0 where the
	/// game keeps it a secret, a P4Affinity for each element, three bits each, and the bits of each P4State.
	inline constexpr u32 P4_FOES_AT = P4_REST;
	inline constexpr u32 P4_FOES = 8;
	inline constexpr u32 P4_FOE_SIZE = 3;
	inline constexpr u32 P4_ELEMENTS = 7;

	enum class P4Affinity : u32
	{
		Usual,
		Weak,
		Strong,
		Null,
		Repel,
		Drain,
		Unknown,
	};

	/// Elsewhere it starts with the ranks of the hero's virtues, four bits each. Then come the social links, two to a value: the
	/// number of the arcana, the rank (from bit 5), and P4_REVERSED or P4_BROKEN.
	inline constexpr u32 P4_VIRTUES_AT = P4_REST;
	inline constexpr u32 P4_VIRTUES = 5;
	inline constexpr s32 P4_MOST_VIRTUE = 5;
	inline constexpr u32 P4_LINKS_AT = P4_VIRTUES_AT + 1;
	inline constexpr u32 P4_LINKS = 21;
	inline constexpr s32 P4_REVERSED = 1 << 9, P4_BROKEN = 1 << 10;

	/// In Marvel: Ultimate Alliance Points holds ALLIANCE_HERO_SIZE values for each of the ALLIANCE_TEAM places of the team, by the
	/// direction of the directional buttons that chooses it: up, right, left and down. The order is AllianceHero, and a place
	/// without a hero has the level 0. From ALLIANCE_POWERS on there is a value for each of the four powers on the buttons of the
	/// one the first player leads (Selected): bits of AlliancePower, or 0. Then come Goals goals, each with how much of it is done
	/// (from bit 8) and of how much, or 0, and GOAL_EXTRA for one that need not be met. From ALLIANCE_MARKS on there is a value for
	/// each of Nearby marks of the game's map: an AllianceMark (from bit 28) and its place, east (from bit 14) and north, both
	/// signed and in ALLIANCE_STEP of the game's unit. East and North are the player's place in the game's own unit. Unexplored
	/// changes with the explored part of the map and with the goals.
	inline constexpr u32 ALLIANCE_TEAM = 4;

	enum AllianceHero : u32
	{
		ALLIANCE_LEVEL, // the lowest 8 bits, and above them the points that the hero can still spend on powers
		ALLIANCE_HEALTH, // with the most in the lower half
		ALLIANCE_ENERGY,
		ALLIANCE_TO_NEXT, // the experience that is missing for the next level, or 0 at the last
		ALLIANCE_PROGRESS, // how much of this level's there is, in thousandths
		ALLIANCE_GAUGES, // the momentum in percent (the lowest 8 bits), a gauge of the hero's own in percent (the next 8), and bits of AllianceState
		ALLIANCE_COLOUR, // of the hero's own gauge, 0xRRGGBB, or 0 without one
		ALLIANCE_HERO_SIZE,
	};

	enum AllianceState : u32
	{
		ALLIANCE_DOWN = 1 << 16,
		ALLIANCE_LED = 1 << 17, // times 1, 2, 4 or 8 for the player who leads the hero
	};

	enum AlliancePower : u32
	{
		POWER_THERE = 1,
		POWER_READY = 2, // there is enough energy for it, or enough momentum
		POWER_COST = 256, // times the energy that it takes
	};

	inline constexpr u32 ALLIANCE_POWERS = ALLIANCE_TEAM * ALLIANCE_HERO_SIZE;
	inline constexpr u32 ALLIANCE_POWER_COUNT = 4;
	inline constexpr u32 ALLIANCE_GOALS = ALLIANCE_POWERS + ALLIANCE_POWER_COUNT;
	inline constexpr u32 ALLIANCE_GOAL_COUNT = 8;
	inline constexpr u32 GOAL_EXTRA = 0x10000;
	inline constexpr u32 ALLIANCE_MARKS = ALLIANCE_GOALS + ALLIANCE_GOAL_COUNT;
	inline constexpr u32 ALLIANCE_MARK_COUNT = POINT_COUNT - ALLIANCE_MARKS;
	inline constexpr s32 ALLIANCE_STEP = 4;

	/// What the game's map marks. Of the first two it shows at the rim where they are, however far away.
	enum class AllianceMark : u32
	{
		Goal,
		Person, // who has something to say or to ask for
		Door,
		Shield, // a place to save and to change the team
		Case,
	};

	/// The texts are pictures that stand for numbers, with a row of characters in Latin-1 for each. "heroes" has the name of each
	/// of the team, "powers" the names of its powers, four for each hero, and "goals" the place's name and then two rows for each
	/// goal, its title and what there is to do. "mapat" has where the upper left corner of the picture "map" is, in the game's own
	/// unit, how much of it is one pixel, and how many pixels it has across and down.
	inline constexpr u32 ALLIANCE_NAME = 32;
	inline constexpr u32 ALLIANCE_LINE = 164;

	/// In Battlefield 2: Modern Combat Points holds what he carries first, Weapons of them: the number of its picture, the rounds in
	/// it and the rounds he has for it.
	inline constexpr u32 COMBAT_WEAPONS = 0, COMBAT_WEAPON_MOST = 5;
	inline constexpr u32 COMBAT_PICTURES = 64; // of weapons
	inline constexpr u32 COMBAT_ROUNDS_SHIFT = 6, COMBAT_NO_ROUNDS = 0x3ff; // for one that needs none
	inline constexpr u32 COMBAT_SPARE_SHIFT = 16, COMBAT_NO_SPARE = 0x3fff;

	/// Then come Nearby marks, COMBAT_MARK_SIZE values each: the place like East (high half) and North, and what it is. That is a
	/// CombatMark, how much it has faded, up to 15, and for a vehicle its type, whose it is and the way it faces, like Facing, or the
	/// colour of an arrow, 4 bits each for red, green and blue. A mark beyond the radar's reach is on its edge.
	inline constexpr u32 COMBAT_MARKS = COMBAT_WEAPONS + COMBAT_WEAPON_MOST, COMBAT_MARK_SIZE = 2;
	inline constexpr u32 COMBAT_MARK_MOST = (POINT_COUNT - COMBAT_MARKS) / COMBAT_MARK_SIZE;
	inline constexpr u32 COMBAT_TYPE_SHIFT = 3, COMBAT_TYPES = 15, COMBAT_FIXED_GUN = 13;
	inline constexpr u32 COMBAT_BEYOND = 0x80;
	inline constexpr u32 COMBAT_FADE_SHIFT = 8;
	inline constexpr u32 COMBAT_SIDE_SHIFT = 12;
	inline constexpr u32 COMBAT_FACING_SHIFT = 16;
	inline constexpr u32 COMBAT_COLOUR_SHIFT = 16;
	enum CombatMark : u32
	{
		COMBAT_SOLDIER = 1,
		COMBAT_VEHICLE,
		COMBAT_ARROW, // a goal
		COMBAT_BLIP,
		COMBAT_GATE, // of a race, whose type is what comes next: the first two are an outer one and the next one of these
	};
	enum CombatSide : u32
	{
		COMBAT_FRIENDS,
		COMBAT_FOES,
		COMBAT_NOBODYS,
		COMBAT_CHOSEN, // one that the game points out
	};

	/// The game's gauge of how the battle goes: a ring, whose part for his own side is in percent, and six wedges, of which some are
	/// lit. The rest of the ring is that of the foes, or nobody's. TimeLeft is what it counts down in some missions, or 0.
	enum CombatEffort : u32
	{
		COMBAT_EFFORT_RING = 1,
		COMBAT_EFFORT_FOES = 2,
		COMBAT_EFFORT_WEDGES = 4,
		COMBAT_WEDGE_SHIFT = 4,
		COMBAT_RING_SHIFT = 8,
	};

	inline constexpr u32 COMBAT_SEATS = 8;
	inline constexpr u32 COMBAT_GOALS = 15, COMBAT_LINE = 64; // characters of a line

	/// In Call of Duty 3 Points holds the Nearby marks of the compass, DUTY_MARK_SIZE values each: how far to the right (high half)
	/// and how far down from its middle, in sixteenths of the game's units, of which the compass is 110 wide; and what it is. That is a
	/// DutyMark, how solid it is and for a goal how solid the ring around it is, up to 15, and how far it is turned clockwise, or for
	/// the ring how wide it is in percent. The goals come first.
	inline constexpr u32 DUTY_MARK_SIZE = 2, DUTY_MARK_MOST = POINT_COUNT / DUTY_MARK_SIZE;
	inline constexpr u32 DUTY_SOLID_SHIFT = 4, DUTY_RING_SHIFT = 8, DUTY_TURNED_SHIFT = 16;
	enum DutyMark : u32
	{
		DUTY_FRIEND,
		DUTY_FOE,
		DUTY_FRIEND_TANK,
		DUTY_FOE_TANK,
		DUTY_GOAL,
		DUTY_GOAL_ABOVE,
		DUTY_GOAL_BELOW,
		DUTY_RING, // only the number of its picture
	};
	inline constexpr u32 DUTY_MAP = 1 << 16;
	inline constexpr u32 DUTY_GOALS = 12, DUTY_LINE = 96; // characters of a line

	/// How it stands with a goal, two bits for each in PrimaryDone, the first lowest.
	enum DutyGoal : u32
	{
		DUTY_NOW = 1,
		DUTY_DONE,
		DUTY_FAILED,
	};

	/// Where the player of Valkyrie Profile 2 is.
	enum Vp2Place : s32
	{
		VP2_FIELD = 1, // a town or the map of the world
		VP2_DUNGEON,
		VP2_FIGHT,
	};

	/// How many lines the pictures "people", "effects", "places", "items", "skills", "attacks" and "foes" of Valkyrie Profile 2 have, which hold
	/// the game's names by its own numbers, and behind the attacks the spells: three numbers and then a text, three characters to a number with the first lowest.
	inline constexpr u32 VP2_PEOPLE = 57, VP2_EFFECTS = 88, VP2_ROOMS = 469, VP2_ITEMS = 704, VP2_SKILLS = 51, VP2_ATTACKS = 304, VP2_SPELLS = 24, VP2_FOE_NAMES = 640;

	/// In Valkyrie Profile 2 Points starts with this for each of Members, in the order of their buttons.
	enum Vp2Member : u32
	{
		VP2_HEALTH, // left
		VP2_HEALTH_CAP,
		VP2_NEXT, // the points of experience that are missing for the next level
		VP2_WHO, // the number of the name, the level (from bit VP2_LEVEL_SHIFT), the button (from VP2_BUTTON_SHIFT), the ailments (from VP2_ILL_SHIFT), a bit each
		VP2_MEMBER_SIZE,
	};
	inline constexpr u32 VP2_PARTY = 4;
	inline constexpr u32 VP2_LEVEL_SHIFT = 8, VP2_BUTTON_SHIFT = 16, VP2_ILL_SHIFT = 24;

	/// Then what the sealstones do that the party holds, and what those do that work on this room: the number of the effect, a byte
	/// each, 0 for none. A stone has one or two effects.
	inline constexpr u32 VP2_HELD_AT = VP2_PARTY * VP2_MEMBER_SIZE;
	inline constexpr u32 VP2_HELD = 8;
	inline constexpr u32 VP2_AROUND_AT = VP2_HELD_AT + VP2_HELD / 4;
	inline constexpr u32 VP2_AROUND = 16;

	/// The rest goes by where he is. In a dungeon it starts with a bit for each room of the map that he has been in, in the order of
	/// the picture "rooms". Then come Nearby foes in his room, two values each: the left edge (high half) and the feet, and the width
	/// (high half) and the height, all in the room's unit.
	inline constexpr u32 VP2_REST = VP2_AROUND_AT + VP2_AROUND / 4;
	inline constexpr u32 VP2_MAP_ROOMS = 64;
	inline constexpr u32 VP2_BODIES_AT = VP2_REST + VP2_MAP_ROOMS / 32;
	inline constexpr u32 VP2_BODIES = 12;

	/// In a fight it starts with two values for each of Members: where he stands, across (high half) and down the battlefield in its own
	/// unit, and which way he looks, in degrees clockwise from the upper edge.
	inline constexpr u32 VP2_STANDS_AT = VP2_REST;
	/// Then comes this for each of Nearby.
	inline constexpr u32 VP2_FOES_AT = VP2_STANDS_AT + VP2_PARTY * 2;
	inline constexpr u32 VP2_FOES = 8;
	enum Vp2Foe : u32
	{
		VP2_FOE_AT, // as for the party
		VP2_FOE_LOOKS, // which way, and how wide what he sees is, in degrees (from bit 9)
		VP2_FOE_REACH, // how far he sees (high half) and from where on
		VP2_FOE_WHO, // the number of the name and what is left of his health, of 1000 (high half)
		VP2_FOE_SIZE,
	};
	static_assert(VP2_FOES_AT + VP2_FOES * VP2_FOE_SIZE <= 64);

	/// Where the party of Tales of the Abyss is.
	enum AbyssWhere : s32
	{
		ABYSS_WORLD = 1,
		ABYSS_TOWN, // or in a dungeon, or any place with a name
		ABYSS_FIGHT,
	};

	/// In Tales of the Abyss Points starts with this for each of Members.
	enum AbyssMember : u32
	{
		ABYSS_HEALTH, // left (high half) and at most
		ABYSS_TECH, // the same for TP
		ABYSS_NEXT, // how many points of experience the next level takes, or 0
		ABYSS_STATES, // a bit for each AbyssState, who it is (from ABYSS_WHO_SHIFT, 1 is Luke), the level, and the overlimit in percent
		ABYSS_MEMBER_SIZE,
	};
	inline constexpr u32 ABYSS_PARTY = 7;
	inline constexpr u32 ABYSS_WHO_SHIFT = 12, ABYSS_LEVEL_SHIFT = 16, ABYSS_LIMIT_SHIFT = 24;
	inline constexpr u32 ABYSS_SHORT_HAIR = 8; // who it is after Luke has cut his hair, which gives him another picture

	/// What is the matter with somebody, in the order in which the game shows it in a fight. The picture "states" has a sign for
	/// each in this order, ABYSS_STATE_SIDE pixels wide. Who has fallen has no HP.
	enum class AbyssState : u32
	{
		Seal,
		Weak,
		Virus,
		Paralysis,
		Poison,
		Stone,
		Burden,
		Attack,
		Defence,
		FonicDefence,
		FonicAttack,
		Speed,
		Count,
	};
	inline constexpr u32 ABYSS_STATE_SIDE = 22;

	/// Then how many there are of the items that are of use in a fight, four to a value with the first lowest: the numbers 1 to 20
	/// of the game, then 40 to 43.
	inline constexpr u32 ABYSS_ITEMS_AT = ABYSS_PARTY * ABYSS_MEMBER_SIZE;
	inline constexpr u32 ABYSS_ITEMS = 24, ABYSS_FIRST_ITEMS = 20, ABYSS_SECOND_ITEM = 40;
	inline constexpr u32 ABYSS_REST = ABYSS_ITEMS_AT + ABYSS_ITEMS / 4;

	/// The rest goes by AbyssPlace. Outside of a fight it is the name of the place, in ASCII, four characters to a value with the
	/// first lowest, up to a 0 or to the end; a bit for each row of the picture "places" that the map of the game shows; and what
	/// the party cooked last: the number of the recipe, who cooked, whether it can cook again, and from bit ABYSS_LARDER_SHIFT on
	/// a bit for each of the ingredients that it has, by their order in the picture "recipes". Then where the ship that flies
	/// stands on the map, like East (from bit 16) and North, or 0 without one.
	inline constexpr u32 ABYSS_NAME_AT = ABYSS_REST, ABYSS_NAME_SIZE = 12;
	inline constexpr u32 ABYSS_MARKS_AT = ABYSS_NAME_AT + ABYSS_NAME_SIZE, ABYSS_MARK_WORDS = 2;
	inline constexpr u32 ABYSS_COOK_AT = ABYSS_MARKS_AT + ABYSS_MARK_WORDS;
	inline constexpr u32 ABYSS_COOK_SHIFT = 8, ABYSS_LARDER_SHIFT = 16, ABYSS_INGREDIENTS = 4;
	inline constexpr s32 ABYSS_SATED = 1 << 12;
	inline constexpr u32 ABYSS_SHIP_AT = ABYSS_COOK_AT + 1;

	/// In a fight it is the artes of Selected: four for the button alone and with a direction (up, down, to the side), and four for
	/// the right stick (up, down, left, right). Each has its number, from ABYSS_CHANGED_SHIFT on the one that it becomes in a
	/// field of fonons, once the player has seen that, what it costs, and who does it. Then comes the foe that Selected aims at: its
	/// name like that of a place, and an AbyssFoe.
	inline constexpr u32 ABYSS_ARTES_AT = ABYSS_REST, ABYSS_ARTES = 8;
	inline constexpr u32 ABYSS_CHANGED_SHIFT = 10, ABYSS_COST_SHIFT = 20, ABYSS_BY_SHIFT = 28;
	inline constexpr u32 ABYSS_FOE_NAME_AT = ABYSS_ARTES_AT + ABYSS_ARTES, ABYSS_FOE_NAME_SIZE = 9;
	inline constexpr u32 ABYSS_FOE_AT = ABYSS_FOE_NAME_AT + ABYSS_FOE_NAME_SIZE;
	enum AbyssFoe : u32
	{
		ABYSS_FOE_LEFT, // its HP, and the most of them, or 0 for both as long as the game keeps them to itself
		ABYSS_FOE_MOST,
		ABYSS_FOE_KNOWN, // two bits for each element: 1 for one that it is weak against, 2 for one that it resists, 0 when not known
		ABYSS_FOE_SIZE,
	};
	inline constexpr u32 ABYSS_ELEMENTS = 6; // earth, water, fire, wind, light and dark

	/// In Devil May Cry Points holds how many he has of the DANTE_ITEMS, which are vital stars, devil stars, untouchables, holy water,
	/// yellow orbs and fragments of a blue orb, then the goal's place on the map in its units and its floor, or DANTE_NO_GOAL, the
	/// flags of the doors that can be locked, 32 to a value with the highest bit first, and up to DANTE_KEYS_MOST other things in
	/// his bag, with the game's group in the second byte and the number in the first. 0 ends that list.
	inline constexpr u32 DANTE_ITEMS = 6, DANTE_GOAL = DANTE_ITEMS, DANTE_LOCKS = DANTE_GOAL + 3, DANTE_LOCK_WORDS = 2;
	inline constexpr u32 DANTE_KEYS = DANTE_LOCKS + DANTE_LOCK_WORDS, DANTE_KEYS_MOST = 16;
	inline constexpr s32 DANTE_NO_GOAL = -100;
	inline constexpr u32 DANTE_STAGE_SHIFT = 8, DANTE_MISSION_SHIFT = 16; // of the part of the game and of the mission in Scene
	inline constexpr u32 DANTE_OTHER_OUTLINE = 8; // a bit of the part: a room of the garden has another outline then

	/// In Devil May Cry 2 Points holds how many there are of each thing, by the game's own numbers, then which heart is in each place
	/// of the amulet, from 1, or 0, how far the four guns and the four swords have got, and two bits for each part of the map, which are
	/// 2 where one is, 1 where one has been, or 0.
	inline constexpr u32 HUNTER_THINGS = 48, HUNTER_HEART = HUNTER_THINGS, HUNTER_HEARTS = 3, HUNTER_LEVEL = HUNTER_HEART + HUNTER_HEARTS;
	inline constexpr u32 HUNTER_LEVELS = 8, HUNTER_AREA = HUNTER_LEVEL + HUNTER_LEVELS, HUNTER_AREAS = 10;
	inline constexpr u32 HUNTER_PERSON_SHIFT = 8, HUNTER_SWORDS_SHIFT = 12; // in Scene

	/// Midnight Club 3 has markers and a table like Need for Speed, and its map is a square of ROAD_MAP as well. Event is the
	/// game's own number of the kind of race: 1 to 3 is driving around, 4 to 6 has checkpoints in any order, and 7 to 9, 18, 21
	/// and 22 in their order. Dial is the speed at the end of the dial. Clip and Magazine are bottles of nitrous, and Nitrous is what
	/// is left of the one that is being used. Boost is in thousandths, of the slipstream or with Turbo of the start with spinning
	/// wheels. Style is the special move, from 1: zone, agro and roar, with Special for how many of them he has, up to 5,
	/// Adrenaline for how much of the next, and Raging for 1 and what is left of the one that is being used. Condition is in
	/// percent, and the table has no gaps. Gate is the number of the next checkpoint, from 0, or in a race with any order how many
	/// are behind him, which have a bit each in Beaten and Unexplored. The numbers "course" have a row for each checkpoint: its
	/// place, east and north, 1 for the finish of a race without laps, and 0. Those of "places" have the place of what waits for him
	/// in the city, a MidnightClubPlace, and 1 for the race of a club that his car is made for. "signs" is a row of cells with the
	/// signs of the last three, and of a club's race for his car and for others. Where he drives alone for a time to beat, in
	/// GoldTime, the points from BOARD_AT on have the time of each lap in place of a table, or 0.
	enum class MidnightClubPlace : s32
	{
		CityRace,
		Hookman,
		ClubRace,
		Garage,
		Tournament,
		Transport,
	};

	/// Where one is in Digital Devil Saga 2. Not every place has a map.
	enum Dds2Place : s32
	{
		DDS2_PLACE = 1,
		DDS2_DUNGEON,
		DDS2_FIGHT,
	};

	/// Points starts with the party of Digital Devil Saga 2, DDS2_MEMBER_SIZE values for each of Members.
	enum Dds2Member : u32
	{
		DDS2_HEALTH, // left (high half) and at most
		DDS2_MAGIC, // the same for MP
		DDS2_STATES, // the game's bits of what is the matter, then who it is (from bit DDS2_WHO_SHIFT, 1 is Serph) and the level (from DDS2_LEVEL_SHIFT)
		DDS2_MISSING, // karma to the next level, or 0
		DDS2_MANTRA, // the number of the mantra that is being learned, or 0
		DDS2_ATMA, // the points that it has so far
		DDS2_MEMBER_SIZE,
	};
	inline constexpr u32 DDS2_PARTY = 5;
	inline constexpr u32 DDS2_WHO_SHIFT = 16, DDS2_LEVEL_SHIFT = 20;
	inline constexpr s32 DDS2_FIGHTS = 1 << 28; // with the states: one of the three who fight
	inline constexpr u32 DDS2_ORDER_SHIFT = 29; // and while it is the player's turn, when it is his: 1 is now, 3 is the last, 0 is not known
	inline constexpr u32 DDS2_TURN_ICONS = 8;
	inline constexpr s32 DDS2_ENEMIES_TURN = 1 << 16; // with TurnIcons: they are the enemies'
	/// Then the names of the area and of the part of it, in ASCII, four characters to a value with the first one lowest.
	inline constexpr u32 DDS2_AREA_AT = DDS2_PARTY * DDS2_MEMBER_SIZE, DDS2_AREA_SIZE = 6;
	inline constexpr u32 DDS2_NAME_AT = DDS2_AREA_AT + DDS2_AREA_SIZE, DDS2_NAME_SIZE = 7;
	/// Then, in a fight, the skills of the one whose turn it is: the number, what it takes (from bit 16) and DDS2_TAKES_HEALTH.
	inline constexpr u32 DDS2_SKILLS_AT = DDS2_NAME_AT + DDS2_NAME_SIZE, DDS2_SKILLS = 8;
	inline constexpr s32 DDS2_TAKES_HEALTH = 1 << 30;

	/// The panel for a disc whose own program is running, or None. The checksum tells revisions of a disc apart.
	Game Identify(std::string_view serial, u32 crc);

	/// The same for a disc whose checksum is not known but that has the serial of a supported one: the panel of the program in main
	/// memory if it is a copy of a supported program that was altered elsewhere, such as in its texts. None for another revision,
	/// and also as long as the program is not in memory yet.
	Game IdentifyCopy(std::string_view serial, std::span<const u8> memory);

	/// Reads one frame from main memory. Valid is 0 while the game has no player to show. In hardcore mode the whole
	/// frame stays empty, as if the game had no panel. Where the scenes of a game lie side by side, a player close to the
	/// border stays in the last one, so that its pictures are not loaded again at every step over it.
	Frame Sample(Game game, std::span<const u8> memory, bool hardcore, s32 last_scene = 0);

	/// Okami. Health and Capacity are the solar energy, OKAMI_SUN for each sun, Magic and MagicCap the ink, OKAMI_INK_POT for each
	/// pot, and Stamina and StaminaCap what is in the astral pouches, OKAMI_POUCH for each. Experience is the praise, Orbs are the
	/// stray beads, Special the demon fangs, and Powers has a bit for each technique of the brush, in the order of the pictures
	/// "strokes" and "plates". Held and Equipped are the divine instruments, from 1, or 0, and Weapons the numbers of the OKAMI_IN_USE
	/// artifacts in use, 8 bits each. Scene is the number of a map, or 0. East and North are in the game's own unit, and Indoors says
	/// that the wolf has no place on this map. Chapter is the name of the place, from 1, or 0. In a dungeon RoomsShown says whether
	/// its map has been found, and Room is the number of the part of it that the wolf is in, or -1.
	inline constexpr s32 OKAMI_SUN = 300, OKAMI_INK_POT = 0x3c00, OKAMI_POUCH = 200;
	inline constexpr u32 OKAMI_TECHNIQUES = 15;
	inline constexpr u32 OKAMI_IN_USE = 3;

	/// Points has the Nearby marks on the map first: an OkamiMark (from bit 28 on), then x and z, 14 bits each, in
	/// OKAMI_MARK_UNIT of the game's units.
	enum class OkamiMark : u32
	{
		Goal,
		Done, // a goal that is reached
		Mirror, // where the game can be saved
		GreatMirror,
		Spring,
		Cat,
		Lock, // a door of a dungeon that is locked
	};
	inline constexpr u32 OKAMI_MARKS = 16;
	inline constexpr float OKAMI_MARK_UNIT = 4;

	/// Then which parts of a dungeon the wolf has been in, a bit for each number that "area" has for a part, and then the Goals: which text
	/// of the picture "goals" says what there is to do.
	inline constexpr u32 OKAMI_SEEN_AT = OKAMI_MARKS;
	inline constexpr u32 OKAMI_GOALS_AT = OKAMI_SEEN_AT + 2;
	inline constexpr u32 OKAMI_GOALS = 5;

	/// And a bit for each of the places with a name that the wolf has been to and can go to now, by the second number that "ways" has for
	/// each way out of a place. The first one is the name's.
	inline constexpr u32 OKAMI_BEEN_AT = OKAMI_GOALS_AT + OKAMI_GOALS;

	/// How many parts the map of a dungeon has at most.
	inline constexpr u32 OKAMI_PARTS = 9;

	/// The picture "names" has a row for the name of each item and then of each place, and "goals" one for each goal with its title
	/// and its text. There are three characters to a number, and '\n' ends a line.
	inline constexpr u32 OKAMI_ITEMS = 0xd0, OKAMI_PLACES = 0x39, OKAMI_NAME_PARTS = 12;
	inline constexpr u32 OKAMI_GOAL_TEXTS = 0x5b, OKAMI_TEXT_PARTS = 330;
	inline constexpr u32 OKAMI_ICONS = 78, OKAMI_ICON_COLUMNS = 10, OKAMI_TECHNIQUE_COLUMNS = 5;
	inline constexpr int OKAMI_LETTER = 40, OKAMI_LETTER_COLUMNS = 16;

	/// Jak X. Event is a JakXEvent. Health, Boost and DarkEco are in thousandths of the game's bars. Held is the weapon on the left one of
	/// the game's round displays and Equipped the one on the right, as the numbers of their pictures with JAKX_YELLOW or JAKX_RED, or 0. They
	/// have Clip and Reserve rounds, or -1 where the game counts none. Laps is 0 where it does not say how many. LapTime is the game's clock.
	/// Aim is a JakXAim, with the number in AimCount. For the first two Medal is the next one that the game names, from bronze 0 on, and
	/// for the others the colour of that player, as in JAKX_WHO. Of two teams Score is what the player's own has, and Medal its colour.
	/// Scene stands for the course and for those who drive on it, with 0x80 for a road, or is 0 without a map, and MapSide is how many metres
	/// 1024 pixels of its picture are. Points has JAKX_CAR_SIZE values for each of the Nearby cars, the first in the race first. In an event
	/// where the game lists nobody it is only the player.
	enum class JakXEvent : s32
	{
		Race = 1, // and then in the game's own order
		DeathRace,
		Freeze, // the clock stands still for a while with each blue box
		TimeTrial,
		DeathMatch,
		Hunt,
		Collect,
		CaptureTheFlag,
		Reversi,
		TeamDeathMatch,
		Football,
		Artifact,
		KingOfTheHill,
		RushHour,
		Assassin,
		Training,
		MoreTraining,
		Boss,
	};
	enum JakXAim : s32
	{
		JAKX_POINTS = 1, // the next medal takes these points
		JAKX_SECONDS, // or a time below this
		JAKX_LEADER, // the points of the first
		JAKX_SECOND, // or of the second, when the player is the first
		JAKX_TEAMS, // of two teams the points of the other one
	};
	enum JakXCar : u32
	{
		JAKX_PLACE, // on the picture of the course, in JAKX_PIXEL of its pixels, to the right (high) and down, or -1 where the game has none
		JAKX_WHO, // the place in the race (bits 0 to 4), the driver from 1 (5 to 9), JAKX_OWN, JAKX_OUT, the number of the colour that the
				  // game has for this player on its map (12 to 15) and which way the car looks, like Facing (from 16)
		JAKX_SCORE,
		JAKX_NAME_AT, // in ASCII, four characters to a value with the first lowest
		JAKX_CAR_SIZE = 6,
	};
	inline constexpr u32 JAKX_CARS = 6, JAKX_NAME = JAKX_CAR_SIZE - JAKX_NAME_AT;
	inline constexpr s32 JAKX_PIXEL = 16;
	inline constexpr s32 JAKX_OWN = 1 << 10, JAKX_OUT = 1 << 11; // the player, and one whose car is destroyed
	inline constexpr u32 JAKX_WEAPONS = 30;
	inline constexpr s32 JAKX_YELLOW = 0x100, JAKX_RED = 0x200; // the colour of the eco that the weapon came with

	/// Then there are Others more marks of the game's map: which one, in the game's own numbers (from bit 24 on), and the pixel, to the
	/// right (from bit 12 on) and down. A car, 1 to 7, has the way it looks in sixteenths of a turn (from bit 28 on).
	inline constexpr u32 JAKX_MARKS = JAKX_CARS * JAKX_CAR_SIZE, JAKX_MARK_COUNT = POINT_COUNT - JAKX_MARKS;

	/// More bits of Shown, after those of RaceDisplay.
	inline constexpr s32 JAKX_SHOWS_RACERS = 128, JAKX_SHOWS_SCORES = 256, JAKX_LAST_SECONDS = 512, JAKX_SHOWS_BONUS = 1024;

	/// FlatOut 2, in Event. The game's own numbers.
	enum class FlatOutEvent : s32
	{
		Race = 0,
		Stunt = 2, // the driver flies through the windscreen
		Derby = 3,
	};
	/// Nitrous is in thousandths, LapTime is the clock of the event, and Scene stands for the map of the course, or is 0. TimeLeft is what a derby leaves the player for the
	/// next hit, in milliseconds. A stunt has its number in Aim, the angle of the throw in Dial, the round in Lap and Laps, and in Score what it
	/// has brought: hundredths where the game writes them, or points. Points has this for each of the Cars, with the first one in front.
	enum FlatOutDriver : u32
	{
		FLATOUT_NAMED, // four characters to a value, the first one lowest
		FLATOUT_NAME = 4,
		FLATOUT_STANDS = FLATOUT_NAMED + FLATOUT_NAME, // where the car is on the map, across (high half) and down, in 65535ths
		FLATOUT_LOOKS, // the driver's colour, and in the lowest byte what is left of the car, in percent
		FLATOUT_BEFORE = FLATOUT_STANDS, // in a stunt: like Score for the two rounds before this one, or -1
		FLATOUT_LAST,
		FLATOUT_IS, // the bits below, from bit 8 on the driver's number and from bit 12 on that of the face
		FLATOUT_DRIVER_SIZE,
	};
	inline constexpr u32 FLATOUT_DRIVERS = 8;
	static_assert(FLATOUT_DRIVERS * FLATOUT_DRIVER_SIZE <= POINT_COUNT);
	inline constexpr s32 FLATOUT_OWN = 1, FLATOUT_OUT = 2, FLATOUT_FINISHED = 4;
	inline constexpr s32 FLATOUT_SEEN = 8; // the game shows how the car is now

	/// OutRun 2006. Event is the game's own number for the kind of drive, of which these are the ones that differ. TimeLeft is in seconds and
	/// LapTime the time since the start. Turbo says whether he is in the slipstream of another car. Score and Orbs, which are the hearts, are -1
	/// where they do not count. Scene stands for the road of the stage, or is 0. Room is the stage's number in the course, Lap which one it is on the way
	/// and Laps how many stages the course has. DialEnd is the highest of the car's gears, and Pilot which of the three passengers he has, or -1. Against a rival Aim says what about: his place, the points or the hearts, and AimCount is what the rival has of these. There Covered and Foe are how far he and the one to beat are on the whole way, in thousandths, or else -1.
	inline constexpr s32 OUTRUN_SCORE = 1, OUTRUN_HEARTS = 2, OUTRUN_MISSION = 5, OUTRUN_RACE = 6, OUTRUN_TRIAL = 7;
	inline constexpr s32 OUTRUN_FOR_PLACE = 1, OUTRUN_FOR_POINTS = 2, OUTRUN_FOR_HEARTS = 3; // or 0 for something else
	/// Points has each stage of the course: the number of its name, from bit 5 on how many stages lie before it, from 9 on its place beside the others,
	/// from 13 and 17 on the numbers of the two that follow on the left and on the right, and in bit 21 whether he has been there. After them it has the
	/// places of the cars on the road, the player's first and then the ones near him, across (high half) and down in 65535ths of the map, or -1, and then the hearts of each
	/// stage on the way, which can be less than 0, or its time in a time trial, or OUTRUN_UNKNOWN.
	inline constexpr u32 OUTRUN_COURSE = 0, OUTRUN_STAGES = 15, OUTRUN_CARS = OUTRUN_STAGES, OUTRUN_CARS_SHOWN = 6;
	inline constexpr u32 OUTRUN_WON = OUTRUN_CARS + OUTRUN_CARS_SHOWN, OUTRUN_WAY = 5;
	inline constexpr s32 OUTRUN_UNKNOWN = -1000000;
	inline constexpr u32 OUTRUN_NAMES = 30, OUTRUN_NOTHING = 15; // no name, and no stage

	/// What Driv3r has on its own display.
	enum DriverDisplay : s32
	{
		DRIVER_HEALTH = 1,
		DRIVER_FELONY = 2,
		DRIVER_DAMAGE = 4,
		DRIVER_CLOCK = 8,
		DRIVER_MAP = 16,
	};

	/// The gauge that a mission of Driv3r can have beside the player's own.
	enum class DriverMeter : s32
	{
		None,
		Health, // of somebody else
		Damage, // of another car
		Level, // green at 0 and red at 1000
		Middle, // green in the middle and red at both ends
	};

	/// Points of Driv3r has MARKER_SIZE values for each of Nearby marks: the place on the map in decimetres (east high, north low),
	/// and a DriverMark (from bit 16) with the way it looks, in degrees clockwise from north. At its
	/// end are the names below the gauges in the middle, in ASCII, four characters to a value with the first lowest.
	enum class DriverMark : u32
	{
		Goal,
		Police,
		Chasing, // the police, while they are after him
	};
	inline constexpr u32 DRIVER_MARKS = 16;
	inline constexpr u32 DRIVER_METERS = 2, DRIVER_NAME_SIZE = 6, DRIVER_NAMES_AT = POINT_COUNT - DRIVER_METERS * DRIVER_NAME_SIZE;

	/// Points of True Crime has MARKER_SIZE values for each of Nearby marks: the place on the map, with the way to the right in the upper half,
	/// and the number of the mark's picture. After them are his task and the name of his weapon, in ASCII, four characters to
	/// a value with the first lowest.
	inline constexpr u32 TRUE_CRIME_PRECINCTS = 20;
	inline constexpr u32 TRUE_CRIME_MARKS = 20, TRUE_CRIME_TASK = TRUE_CRIME_MARKS * MARKER_SIZE, TRUE_CRIME_TASK_SIZE = 16;
	inline constexpr u32 TRUE_CRIME_WEAPON = TRUE_CRIME_TASK + TRUE_CRIME_TASK_SIZE, TRUE_CRIME_WEAPON_SIZE = 5;
	static_assert(TRUE_CRIME_WEAPON + TRUE_CRIME_WEAPON_SIZE <= POINT_COUNT);

	/// In Onimusha 3 Points holds two bits for each room of the map first, in the order of the game's numbers for them: 0 for one that the
	/// map does not show, 1 for one that he has not been in, 2 for one that he has, and 3 where he is. Then it has the weapons of all heroes in
	/// the game's order, 0 for one that this hero does not have, else bit 0, how far it has got from bit 1 on, and the magic in it from bit 4
	/// on. After them there is how many arrows of each kind he has, and grenades as the last kind. At last there are the things that he
	/// carries: the game's number (high half) and how many.
	inline constexpr u32 SAMURAI_STATES = 0, SAMURAI_ROOMS = 16, SAMURAI_ARM = 1, SAMURAI_ARMS = 21;
	inline constexpr u32 SAMURAI_SHOT = SAMURAI_ARM + SAMURAI_ARMS, SAMURAI_GRENADES = 6;
	inline constexpr u32 SAMURAI_THING = SAMURAI_SHOT + SAMURAI_GRENADES, SAMURAI_THINGS = 36;
	inline constexpr s32 SAMURAI_SOULS = 5; // as many purple ones change him
	inline constexpr s32 SAMURAI_NO_MAP = 16, SAMURAI_HERO_SHIFT = 8; // in Scene
	static_assert(SAMURAI_THING + SAMURAI_THINGS <= POINT_COUNT);

	/// In Onimusha: Dawn of Dreams Points begins with the parts of the map that they have been to: 32 rows, each with a bit for each of its 32
	/// parts. Then it has six numbers for each hero, first for the one that one plays: health, magic and power, each with the most there can be
	/// in the high half; the level, from bit 8 on that of the weapon and from bit 16 on its element; the place on the map; and the experience
	/// that is missing for the next level. The place is 0 when there is none, or 1, the direction from bit 1 on, clockwise from the upper edge,
	/// and the place on the map's picture in quarters of its dots, across from bit 10 on and down from bit 21 on. After them there are the
	/// things that can be used up, two in each number: which it is, and from bit 8 on how many.
	inline constexpr u32 DAWN_ROWS = 32, DAWN_HERO = 32, DAWN_HEROES = 2, DAWN_HERO_SIZE = 6, DAWN_THING = DAWN_HERO + DAWN_HEROES * DAWN_HERO_SIZE, DAWN_THINGS = 40;
	inline constexpr s32 DAWN_NO_MAP = 63, DAWN_WHO_SHIFT = 6, DAWN_WHO_BITS = 9, DAWN_NOBODY = 5; // in Scene
	inline constexpr s32 DAWN_ORDERS = 4;
	inline constexpr u32 DAWN_ORDER_NAMES = 0x1000; // the numbers of the orders among the names, as the things have theirs
	static_assert(DAWN_THING + DAWN_THINGS / 2 <= POINT_COUNT);

	/// Fatal Frame III. Pilot is who is played: 0 is Rei, 1 Miku and 2 Kei. Storey is the floor of the map: five of the manor from the lowest
	/// on, then three of the house, or -1. East and North are in tenths of the map's dots, and North grows downwards. Room is the number
	/// of the room in the game's table, or -1. Held is the film in the camera, from 0, or -1.
	/// Points has how each room is on the map, two bits each: 1 is known, 2 is where one has been. Then the same for the doors: 1 is open and
	/// 2 is closed. Then how many there are of each thing, a byte each. The first of each value is lowest.
	inline constexpr u32 TORMENTED_FLOORS = 8, TORMENTED_ROOMS = 125, TORMENTED_ROOMS_AT = 0;
	inline constexpr u32 TORMENTED_DOORS = 96, TORMENTED_DOORS_AT = TORMENTED_ROOMS_AT + (TORMENTED_ROOMS + 15) / 16;
	inline constexpr u32 TORMENTED_THINGS = 69, TORMENTED_THINGS_AT = TORMENTED_DOORS_AT + TORMENTED_DOORS / 16;
	/// The numbers of the doors in the house begin at 300. Here all are in one row.
	constexpr u32 TormentedDoor(u32 number) { return number >= 300 ? number - 220 : number < 80 ? number : TORMENTED_DOORS; }

	/// The kinds of signs that the numbers "marks" have for the map, each with this many rooms that it touches.
	enum TormentedSign : s32
	{
		TORMENTED_DOOR,
		TORMENTED_SAVE_POINT,
		TORMENTED_EXIT,
	};
	inline constexpr u32 TORMENTED_SIGN_ROOMS = 4;
	/// "names" has a row for each place, then for each room and then for each thing, with three letters to a number, by their places in the picture "letters".
	/// That has 21 of them in a row. "things" has the pictures of the things.
	inline constexpr u32 TORMENTED_PLACES = 19, TORMENTED_NAME_PARTS = 10;
	inline constexpr int TORMENTED_LETTER = 72, TORMENTED_THING = 96, TORMENTED_THING_COLUMNS = 12;

	/// Xenosaga Episode I. Area is the number of the place in "places", and Selected the one of Members whose turn it is, or -1. Points has XENO_MEMBER_SIZE
	/// values for each of Members, those who fight first, and then what a fight has from XENO_REST on, or what they have learned.
	enum XenoMember : u32
	{
		XENO_WHO, // the face, from 1, and the level, a byte each, then the AP and how often he can boost, four bits each, his XENO_NAME and XENO_FRONT
		XENO_HEALTH, // left (low half) and at most (high half), like the next
		XENO_ETHER,
		XENO_NEXT, // what is missing to the next level
		XENO_EXPERIENCE,
		XENO_POINTS, // for techs (low half) and for ether
		XENO_SKILLS, // the points for skills, and from bit 16 how full the boost gauge is, in percent
		XENO_STATE, // what the game says is the matter with him now: the row of its name in "names", and from bit 16 the place of its icon from 1, or 0
		XENO_MEMBER_SIZE,
	};
	inline constexpr u32 XENO_PARTY = 6, XENO_REST = XENO_PARTY * XENO_MEMBER_SIZE;
	inline constexpr u32 XENO_NAME = 24; // six bits from here on have the place of the name among the XENO_PEOPLE
	inline constexpr u32 XENO_FRONT = 1u << 31; // one of those who fight

	/// In a fight: whose face is at each of the five places for the next turns, a byte each: 1 to XENO_FACES, one of the three kinds of enemies after
	/// them, or 0. The last place is for the one who boosts or has asked for it. The byte after them is the event slot (1 nothing, 2 critical
	/// hits, 3 boost, 4 points), and the half after that has the XENO_KINDS.
	inline constexpr u32 XENO_TURNS = XENO_REST, XENO_TURN_PLACES = 5, XENO_FACES = 12;
	/// The target: the row of its name and from bit 16 its kind from 1, or 0 for one of the party, and then its health, or -1 where the game has question marks.
	inline constexpr u32 XENO_TARGET = XENO_TURNS + 2;
	/// Everyone who still stands on the game's small map: the place in its dots (a byte each to the right and down), then a bit for an enemy, two for
	/// the colour, one for the target and one that is set.
	inline constexpr u32 XENO_MARKS = XENO_TARGET + 2, XENO_MARK_COUNT = 8;
	/// The attacks of the one whose turn it is: six with one or two buttons and then six techs, by their rows in "names", a byte each.
	inline constexpr u32 XENO_ATTACKS = XENO_MARKS + XENO_MARK_COUNT, XENO_ATTACK_COUNT = 12;
	/// The weapon that some of them have for one button: the row of its name, and from bit 16 its rounds and one more, or 0 when it needs none. It is
	/// XENO_MACHINE for somebody in a machine: then the three values of the attacks are three such weapons, for the square, the triangle and the circle.
	inline constexpr u32 XENO_WEAPON = XENO_ATTACKS + XENO_ATTACK_COUNT / 4;
	inline constexpr s32 XENO_MACHINE = -1;
	static_assert(XENO_WEAPON < POINT_COUNT);

	/// Outside a fight: the six techs of each of Members in the same way, and in the half after them the XENO_KINDS. The other six attacks are those that he
	/// has from the beginning, which the names have one after the other in the order of the people, when XENO_USUAL is set.
	inline constexpr u32 XENO_TECHS = XENO_REST, XENO_TECHS_SIZE = 2;
	inline constexpr u32 XENO_KINDS = 16; // from this bit on one for each attack, set for those that the game has in its second colour
	inline constexpr u32 XENO_USUAL = 1u << 28;

	/// "names" has rows with three letters to a number, by their places in the picture "letters", which has 25 of them in a row: the attacks by the
	/// game's numbers, then everyone who can fight, the enemies, the states and the weapons. In "places" a number of the game's comes before two such names.
	inline constexpr u32 XENO_NAME_PARTS = 6, XENO_PLACE_PARTS = 4;
	inline constexpr u32 XENO_ATTACK_NAMES = 98, XENO_PEOPLE_AT = XENO_ATTACK_NAMES, XENO_PEOPLE = 33, XENO_FOES_AT = XENO_PEOPLE_AT + XENO_PEOPLE;
	inline constexpr u32 XENO_FIRST_FOE = 33, XENO_FOES = 134, XENO_STATES_AT = XENO_FOES_AT + XENO_FOES, XENO_STATES = 65;
	inline constexpr u32 XENO_WEAPONS_AT = XENO_STATES_AT + XENO_STATES, XENO_WEAPONS = 292;
	inline constexpr int XENO_LARGER = 3; // how much larger than the game's its pictures are here

	/// The items of a game's own display that the panel can draw in their place. A set of them has a bit for each.
	enum class Item : u32
	{
		Map,
		Speed, // with the gear and the revs
		Rank,
		Lap,
		Times,
		Health,
		Stamina,
		Weapon,
		Foe, // the bar of the one he fights
		Money,
		Adrenaline,
		HeroPoints,
		Wanted,
		Clock,
		Ammunition,
		Heat,
		Energy,
		Magic,
		Rage,
		Size,
		Goal,
		Camouflage,
		Party,
		Compass,
		Turns, // the order in which everyone in a fight acts
		Altitude,
		Score,
		Style,
		Crew,
		Other, // something that no page draws, so that what goes with it stays too
	};

	constexpr u32 Bit(Item item) { return 1u << static_cast<u32>(item); }

	/// Takes items of a game's own display off its screen while the panel draws them, and puts them back. It writes to the
	/// game's memory between two of its instructions, so all of it belongs on the emulator thread. Which items can go,
	/// and how, is in the file of the game. An item that cannot stays on both screens.
	class OwnDisplay
	{
	public:
		bool HasWork(u32 items) const { return items || !m_taken.empty() || m_look_for_marks; }

		/// Once per field. Takes off those of `items` that are on the screen, but only while there are gauges to read, and
		/// puts back what it has taken off and the panel no longer draws. In hardcore mode the game keeps everything.
		/// Returns whether it wrote to memory, which it does only when something changes. For a player without the panel it
		/// does nothing at all.
		bool Update(Game game, std::span<u8> memory, u32 items, bool hardcore);

		/// Puts everything back, for a state that has to be the same as without the panel, or because the game goes on without
		/// one. The next Update takes it off again.
		void PutBack(Game game, std::span<u8> memory) { Update(game, memory, 0, false); }

		/// What was taken off before belongs to another state of the game. The new one can have been saved with items off.
		void OnStateLoaded()
		{
			m_taken.clear();
			m_look_for_marks = true;
		}

	private:
		/// A word that was written to and still hides something, with what it takes to put it back when the game cannot be asked.
		struct Taken
		{
			u32 items, address, bits, hidden, shown;
			u32 proof, proven; // see Switch
		};
		std::vector<Taken> m_taken;
		bool m_look_for_marks = false; // whether the marked words of a state that was loaded are still to be looked at
	};
} // namespace GamePanels
