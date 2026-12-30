// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Reads what a game shows on its own gauges (health, speed, map position) out of its memory, for a panel on a
// second screen. Each game is a folder in panels/ with its reader and its pictures (see Panel.h), its page and their
// tests, and a Panel.def that names its discs. The readers only read: every address is a constant of the identified program,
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
	// The names and the order of Field are repeated in GamePanelNative.kt, and a unit test compares them with this file.
	// The app finds the pages of Game by name.
	enum class Game : s32
	{
		None,
#define PANEL(name, page) name,
#define DISC(name, serial, crc)
#include "GamePanels/PanelList.h"
#undef PANEL
#undef DISC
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
		// Shadow of the Colossus, all in thousandths. Points holds places on the game's map in decimetres (east high,
		// north low). First the horse if Nearby is 1, then a place for each colossus whose bit is set in Beaten.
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

	/// The panel for a disc whose own program is running, or None. The checksum tells revisions of a disc apart.
	Game Identify(std::string_view serial, u32 crc);

	/// The same for a disc whose checksum is not known but that has the serial of a supported one: the panel of the program in main
	/// memory if it is a copy of a supported program that was altered elsewhere, such as in its texts. None for another revision,
	/// and also as long as the program is not in memory yet.
	Game IdentifyCopy(std::string_view serial, std::span<const u8> memory);

	/// The names of Game, in its order.
	std::span<const char* const> GameNames();

	/// Reads one frame from main memory. Valid is 0 while the game has no player to show. In hardcore mode the whole
	/// frame stays empty, as if the game had no panel. Where the scenes of a game lie side by side, a player close to the
	/// border stays in the last one, so that its pictures are not loaded again at every step over it.
	Frame Sample(Game game, std::span<const u8> memory, bool hardcore, s32 last_scene = 0);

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
