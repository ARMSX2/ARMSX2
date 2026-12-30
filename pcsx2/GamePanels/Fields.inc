// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Word order for the native frame and the Kotlin page. Keep existing offsets stable.
// New per-game values belong in panels/<Family>/Frame.def.

FIELD(Id)
FIELD(Valid)
FIELD(Generation)
FIELD(Health)
FIELD(Capacity)
FIELD(Armour)
FIELD(Money)
FIELD(Wanted)
FIELD(Hour)
FIELD(Minute)
FIELD(Vehicle)
FIELD(Speed)
FIELD(Condition)
FIELD(East)
FIELD(North)
FIELD(Facing) // degrees clockwise from north
FIELD(Clip)
FIELD(Reserve)
FIELD(Magic)
FIELD(MagicCap)
FIELD(Rage)
FIELD(Eyes)
FIELD(Feathers)
FIELD(Stamina)
FIELD(StaminaCap)
FIELD(Camo)
FIELD(Uniform)
FIELD(Face)
FIELD(Heat)
FIELD(Energy)
FIELD(Charging)
FIELD(Selected) // which of Weapons is in hand, or -1
FIELD(Weapons)
FIELD(Diameter)
FIELD(StartDiameter) // the ball's size when the level began
FIELD(GoalDiameter) // the size to reach in this level, or 0 when there is none
FIELD(Nearby)
// Changes when the pictures loaded for the game are no longer the right ones. Always 0 for most games.
FIELD(Scene)
// A race. Times are in milliseconds, fractions and distances in hundredths.
FIELD(Miles) // whether Speed, which is as the game shows it, is in miles
FIELD(Gear) // 0 is reverse, and NEUTRAL stands between it and the first
FIELD(Revs)
FIELD(RedLine)
FIELD(DialEnd)
FIELD(Rank)
FIELD(Cars)
FIELD(Lap)
FIELD(Laps)
FIELD(LapTime)
FIELD(LastLap)
FIELD(BestLap)
FIELD(Shown) // bits of RaceDisplay
FIELD(Throttle)
FIELD(Brake)
FIELD(Turbo) // whether the car has one
FIELD(Boost) // in the game's own unit
FIELD(Fuel)
FIELD(Tank) // 0 when the event uses no fuel
FIELD(Halted) // whether the game's own pause menu is open
FIELD(GoldTime) // the times to beat in a licence test, like the times above, or 0 where there are none
FIELD(SilverTime)
FIELD(BronzeTime)
FIELD(Foe) // the number of the colossus to beat next, or 0 until the player has met it
FIELD(FoeHealth)
FIELD(FoeCapacity) // 0 while it is not there
FIELD(Beaten) // a bit for each colossus, the first one lowest
FIELD(HorseAway) // metres to the horse, which its place on the map does not give: that depends on the height too
FIELD(Experience) // since the last level of health
FIELD(ExperienceCap) // what the next one takes, or 0 at the last
FIELD(Unexplored) // how many pixels or cells of the area's map the player has yet to uncover, or -1 without a map
// Spider-Man, in thousandths: Capacity of the most it can become, and Health and Healing of Capacity.
FIELD(Healing) // up to where health comes back by itself
FIELD(Adrenaline)
FIELD(HeroPoints)
FIELD(Progress) // towards the next of the points
FIELD(Indoors) // whether he is in a building, where there is no map
FIELD(InFight)
FIELD(Members) // how many the party has
FIELD(Foes) // how many kinds of enemies he fights, or -1 outside a fight
FIELD(Bank) // the money that is not on hand
FIELD(Night) // whether it is night
FIELD(Room) // stands for the area he is in, where a map shows several; in Resident Evil 4 its number on the map, or -1
FIELD(Height) // of his place, in the unit of East and North
FIELD(Spell) // which of Weapons is the magic in hand, or -1
FIELD(Keys) // the muse keys
FIELD(Trident) // whether he has it
// Resident Evil 4. Clip and Reserve are the rounds in the weapon in hand and the ones he carries for it. Scene is the
// part of the game that a map shows, or 0 without one.
FIELD(PartnerHealth)
FIELD(PartnerCapacity) // 0 while she is not with him
FIELD(Magazine) // how many rounds the weapon in hand holds, -1 when it never runs out, or 0 when it takes none
FIELD(CaseColumns)
FIELD(CaseRows)
FIELD(RoomsShown) // a bit for each room of the map
FIELD(RoomsEntered)
FIELD(RoomsSealed)
FIELD(Destination) // the number of the mark on the map where he has to go, or -1
FIELD(Merchants) // a bit for each merchant's mark on the map that shows now
FIELD(Dial) // which of the four forms the dial of an armored core's radar has
FIELD(Radar) // whether the machine has a radar; without one there is only the dial
FIELD(Held) // the number of the item in his hand, also of a wrench or a gadget, or 0
// God Hand. Progress is through its Level, in thousandths, and Selected the place on the wheel that is up for choice while
// the wheel is open, or -1.
FIELD(Level) // from 1; the last of the HAND_LEVELS says DIE instead of a number
FIELD(Tension)
FIELD(TensionCap)
FIELD(TensionNeeded) // to unleash the God Hand
FIELD(Unleashed) // whether it is
FIELD(Orbs) // what moves from the wheel cost, or in Jak and Okami what he has found
FIELD(OrbsCap)
FIELD(FirstAid) // how many kits he carries
FIELD(Grenades)
FIELD(PrimaryDone) // how many objectives of a mission are achieved
FIELD(SecondaryDone)
FIELD(SecondaryAll) // 0 when the difficulty has none
FIELD(SecondaryWanted) // how many of them the mission asks for
FIELD(Turned) // how far the game turns the map for its small one, in degrees clockwise, or in tenths of one
// Ace Combat 5. Clip is the rounds in the gun, or -1 when they never run out, Reserve the missiles and Selected whether
// the special weapon is chosen. East and North are in the game's own unit there, 2048 to 400 metres.
FIELD(Special) // how many the special weapon has left
FIELD(Altitude) // as the game shows it: in feet when Speed is in miles, or else in metres
FIELD(Score)
FIELD(TimeLeft) // in hundredths of a second
FIELD(Arcade) // whether it is a stage of the arcade mode, which has no wingmen but a number of targets
FIELD(Downed)
FIELD(Targets)
FIELD(Order) // what the wingmen have been told, a WingOrder, or 0 when the game does not show it
FIELD(Warnings) // bits of SkyWarning
FIELD(Reach) // how far the radar looks ahead, in the unit of East and North
FIELD(MapSide) // how much of the world the map shows that the game has in the radar's place while a button is held, or 0
FIELD(MapEast) // the middle of that map
FIELD(MapNorth)
FIELD(Jammed) // whether the game has noise on the radar
FIELD(Rings) // how many circles the game has on the radar or on the map, for what the radar of the foes sees
// Metal Gear Solid 2. Held is the weapon, Clip and Magazine are the rounds in it, and Breath is in thousandths.
FIELD(Equipped) // the item he uses, or 0. This and Held count the squares of the picture "gear".
FIELD(Breath)
FIELD(BreathCap) // 0 while it does not count
FIELD(Others) // how many more gauges there are
FIELD(Phase) // an AlertPhase
FIELD(Alarm) // how much of the phase is left, in thousandths
FIELD(Doors) // how many walls that can move are on the radar
FIELD(Weak) // whether his life shows in another colour, as it does when there is little or he bleeds
// Scarface. Health and Capacity are the game's own numbers, Condition is in thousandths, and Shown has the bits of
// ScarfaceDisplay. Clip is -1 for a weapon that needs no rounds, and Magazine the grenades of a rifle that has some.
FIELD(Balls) // in thousandths
FIELD(Raging) // whether the balls are being used up in blind rage
FIELD(CopHeat) // in thousandths, like the next
FIELD(GangHeat)
FIELD(Seen) // up to 1000 how much the police have noticed of him, and up to 2000 how much of the time to get away is over
FIELD(Circles) // how many there are on the map, see CIRCLE_SIZE
FIELD(Drugs) // in grams, that he carries
// Need for Speed. Money is -1 where the game has none, and Boost goes from -1000 to 1000 on the game's dial. In Undercover
// Factor is in halves, or 0 without one, and Experience is what he has of the points that he needs for the next half.
FIELD(Nitrous) // in thousandths of a full bottle, up to two of them, or -1 without one
FIELD(Covered) // how much of a race without laps lies behind him, in percent, or -1 when the game does not say
FIELD(Board) // how many rows the table of the cars in the race has
FIELD(Route) // how many points the route has that the game leads him on, from next to him on
FIELD(SlowMotion) // what is left of it, in thousandths, or -1 without
FIELD(Chase) // a RoadChase
FIELD(ChaseTime) // since the police are after him, in milliseconds
FIELD(Police) // how many of them there are
FIELD(Wrecked) // how many he has put out of action
FIELD(Damaged) // and how many he has damaged
FIELD(Backup) // in how many milliseconds more of them come, or 0
FIELD(Caught) // in thousandths: 1000 when they have him, -1000 when he has lost them
FIELD(Hidden) // how much of the time is over that he has to stay out of their sight, in thousandths
FIELD(Cost) // that he causes the state in the chase, in dollars
FIELD(Bounty)
FIELD(Milestones) // how many the game lists
FIELD(Gate) // how many tollbooths he has passed, and of how many
FIELD(Gates)
FIELD(Crew) // in thousandths, how ready the one of his crew is who drives with him, or -1
FIELD(Wingman) // what that one is good at: 1 for blocking others, 2 for finding short cuts, 3 for the slipstream
FIELD(Driven) // how far he has come in a race that only ends with its time, in feet with Miles and else in metres
FIELD(Painted) // changes with the marks and the course on the map, or 0 without them
// Shaolin Monks. Members is how many play, and Room the Scene of the map they are on, or 0 where there is none.
FIELD(Secrets) // in how many rooms they have found all there is to find
FIELD(SecretsCap) // how many have something
// Devil May Cry 3. Scene is the mission's number, and Magic the devil trigger, of which 1000 are one of the game's runes.
// Experience is the style's.
FIELD(Style) // in the game's own numbers
FIELD(StyleLevel) // from 0 to 2
FIELD(Triggered) // whether he is in his devil form
FIELD(Controls) // the button of each DevilControl, four bits each with the first lowest: which bit it has in the pad's own word
FIELD(Moves) // how many moves he has with the weapon in hand
FIELD(StyleMoves) // and in his style with that weapon and with the gun in hand
// Sly 3. Scene is the number of the area with a map, or 0. East and North are in the game's own unit, about a centimetre.
FIELD(Thief) // who is played: a SlyThief
FIELD(GadgetL1) // the gadget on this button: its number in the game (the lowest 8 bits), what it costs in gadget power (the next
FIELD(GadgetL2) // 8), and whether it costs that for as long as it is held (bit 16). 0 for a button without one
FIELD(GadgetR2)
FIELD(Goals) // how many lines about the job there are in Points
// Jak II and Jak 3. Held is the gun he used last, from 1, and Selected the one in his hands, from 0, or -1. Radar is how
// far the game's small map reaches, in hundredths of the map's pixels, or 0 while there is none.
// Condition is the vehicle's in percent and Boost the turbos it has, or -1 while the game does not show them.
FIELD(Gems)
FIELD(DarkEco) // in percent
FIELD(LightEco)
FIELD(Guns) // a bit for each he has: three of a kind, red, yellow, blue and dark
FIELD(Powers) // a bit for each that eco gives him: the dark Jak, then what he can do, and in Jak 3 from bit 6 on the same of the light one
FIELD(Changed) // 1 while he is the dark Jak, 2 while he is the light one
// WipEout Fusion. Health and Capacity are the shield's, Held is the weapon, from 1, with Clip rounds where the game counts them,
// and DialEnd is the speed at the end of the gauge. Cars are the ships that still fly. Best is of this race, and Laps is 0 where
// there is no last one.
FIELD(Event) // a WipeoutEvent
FIELD(Pilot) // two for each of the eight teams, in the game's order
FIELD(LapRecord) // the best lap there has been on this course, in a time trial
FIELD(Factor) // by how much the points of the zone are multiplied
FIELD(Aim) // a WipeoutAim, in a challenge
FIELD(Medal) // the next one that it can bring: 0 is bronze, 2 is gold
FIELD(AimCount) // which place, how many ships or laps, or how many milliseconds
FIELD(Eliminated) // how many ships the player has destroyed, in a challenge
// Dirge of Cerberus. Scene is the number of a map, from 1, or 0 where there is none. East and North are in sixteenths of
// its picture's pixels, from the middle. Selected is the gun in hand, and Points has the rest of what he carries.
FIELD(StoryStep) // how far the story is in this area, from 1. What there is to do and the marks go by it
FIELD(Materia) // the kind of the materia that the gun in hand has, from 1, or 0
FIELD(MateriaLevel) // and its level, from 1
FIELD(Ailments) // a bit for each abnormal state he is in, by the game's own numbers, of which 1 to 4 have an icon
FIELD(Chain) // how many he has beaten in a row, or 0
FIELD(Chosen) // which row of the bag is the item that he can use now, or -1
FIELD(BagRows)
FIELD(Bagged) // how many places of the bag are taken, which can be more than there are rows
FIELD(BagCap)
FIELD(Killchains) // since the start of the chapter, like the next ones
FIELD(Accuracy) // in percent
FIELD(Criticals)
FIELD(Tasks) // what else the game counts in this chapter, such as civilians that he has saved
FIELD(Chapter) // the row of its name in a picture of the panel, or 0
// Sly Cooper. Scene is the world, from 1 to 5, THIEF_HIDEOUT in the hideout, whose rooms have the maps of all of them, or 0 in
// Paris, which has none. Room is the level's number in its world, Progress how much of the game is done, in percent, Selected
// the move that the button does, or -1, and Powers has a bit for each that he can choose.
FIELD(Lives)
FIELD(Charms) // how many hits they still take
FIELD(Bottles) // the clues of this level that he has found
FIELD(BottlesCap) // 0 where there are none
// Persona 4. Scene is the number of the persona that the hero has now, or -1. Members are the party with him first, and
// Selected is the one of them whose turn it is in a fight, or -1. East and North are where he is on the floor's map, in
// hundredths of a cell from its upper left corner. Points has the rest.
FIELD(PersonaPlace) // a P4Place
FIELD(Day) // counted from the 1st of April, which is 0, with P4_HOLIDAY, or -1
FIELD(TimeOfDay) // which of the game's words for it, or -1
FIELD(Weather) // which of the game's pictures for it, or -1 where the game shows none
FIELD(PersonaLevel) // of the persona that the hero has now
FIELD(Missing) // how many points of experience it needs for the next level
FIELD(Mapped) // which map it is, as the picture "cells" says too, or 0 without one
// Champions of Norrath and both parts of Dark Alliance. Reserve is the arrows, or -1 without any, East and North are in
// hundredths of the map's cells, from its western and southern edge, and Points has the skills and the marks. Face is the
// number of the frame with his face in Dark Alliance, and Selected the spell that he casts in the first part, or -1.
FIELD(HealthPotions)
FIELD(ManaPotions)
FIELD(Burden) // what he carries weighs, in tenths
FIELD(BurdenCap)
FIELD(Learning) // whether he has reached a new level and not yet chosen what to learn
FIELD(View) // where the camera looks, like Facing
FIELD(Uncovered) // goes up with what is uncovered of the map, and is 0 without a map
FIELD(Area) // stands for the area he is in
FIELD(Quests)
FIELD(Words) // stands for everything in the picture "words"
// Battlefield 2: Modern Combat. Health is in thousandths, and Condition the same of the Vehicle he is in, whose picture's name
// that stands for, or 0 on foot and at a fixed gun. Held is the picture of the weapon of either, or -1 on foot and in a seat
// without one. While he uses one of them he has no Weapons of his own. East and North are in sixteenths of the map's
// pixels, from its upper left corner, and Radar is how far the game's radar reaches in them, or 0 while there is none. Boost
// has 1000 for each of its five levels, Factor is 0 while the points count once, and Goals stands for the texts of the goals.
FIELD(Kit) // the kind of soldier, from 1
FIELD(Pose) // whether he stands, crouches, lies or swims
FIELD(Seats) // two bits for each of the vehicle's: 1 for a free one, 2 for a taken one
FIELD(Played) // for how long, in seconds
FIELD(Effort) // a CombatEffort, or 0 while the game does not show it
// Call of Duty 3. Radar is 1 while the game shows its compass, 2 while it has a map of the roads in the compass's place, and 0
// without either. Facing is how far that is turned, in tenths of a degree. East and North are his place on the map, from its
// upper left corner in parts of DUTY_MAP, and Scene stands for the map or is 0. Held and Weapons are the numbers of the weapon in hand and of the other one, or 0. Clip, Reserve, Grenades and
// Special, the smoke grenades, are -1 while the game has none to show, and Kit is 1 for the grenades of the other side. In a
// tank Vehicle is 1 and Condition its health in thousandths. Goals stands for all texts.
// Valkyrie Profile 2. Money is his OTH, and Room the game's number of the room or the part of a town that he is in. Members
// are the party. In a dungeon Mapped stands for its map, as the picture "rooms" says too, and East and North are where the
// player is in his room, in the game's own unit. In a fight Mapped stands for the battlefield, as the picture "field" says too,
// Nearby are the foes that still stand, and Selected is the one of them that the game points at, or -1. Points has the rest.
FIELD(ValkyriePlace) // a Vp2Place
FIELD(Crystals) // the magic crystals that he has
FIELD(Outfit) // stands for the abilities, the equipment and the skills of the party, as the picture "outfits" says too
FIELD(Treasures) // how much of the treasure of the dungeon he has found, in percent, or -1 without any
FIELD(Explored) // how many of its rooms he has been in, in percent
FIELD(ActionPoints) // in a fight, of 100
FIELD(HeatLeft) // what is left of the heat gauge in a fight, of 100
FIELD(Leading) // the one of Members whom the player moves in a fight, or -1
// Tales of the Abyss. Scene is the picture of the world map that goes with the story, from 1, East and North are the party's
// place on it in hundredths of its pixels from the upper left corner, and Played is the time that the game counts. Members
// are the party in its order, or the ones in a fight, where Selected is the one that the player moves, or -1.
FIELD(AbyssPlace) // an AbyssWhere
FIELD(AbyssDiary) // stands for the newest page of the synopsis, or 0 without any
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
FIELD(Storey) // the floor of the map that he is on, 0 for the first one
FIELD(Tally) // what the game counts beside its clock in some secret missions, or -1
FIELD(InMenu) // whether the game shows its own menu, with gauges of its own
// Digital Devil Saga 2. Scene is the number of the area whose map the game has, or 0 without one, and Mapped stands for what
// the player has seen of it, as the picture "seen" says too. East and North are his place on the map in the game's own unit,
// Storey its floor there, from 0, and Facing and View go from north. Members are the party, those who fight first. In a fight
// Selected is the one of Members whose turn it is, or -1.
FIELD(SagaPlace) // a Dds2Place
FIELD(SolarNoise) // from 0, which is the least, to 8 and down again to 15
FIELD(TurnIcons) // in a fight: two bits for each icon that is left, 1 for a half one and 2 for a whole one, and DDS2_ENEMIES_TURN
// Driv3r. Health, Heat (his felony) and Condition (of the car) are in thousandths, Shown has the bits of DriverDisplay, and
// Scene is the city, from 1, or 0 without a map. Held is the weapon, from 1, Reserve is -1 when it never runs out, and TimeLeft
// can be below 0. Chase is 1 while the police are after him.
FIELD(DriverMeters) // how many the game has in the middle at the top, up to two
FIELD(DriverFirst) // the first of them: a DriverMeter (from bit 16) and its level in thousandths
FIELD(DriverSecond) // the second one
// True Crime: New York City. Health, Stamina, Wanted (his complaints) and Progress (to the next Rank) are in thousandths. Held is
// the number of the weapon's picture, from 1, Clip its rounds and Magazine how many it can have, or what a weapon without rounds can
// still take. East and North are the place on the map in sixteenths of its pixels, or -1. Vehicle is 1 for a car and 2 for a motorcycle.
FIELD(TrueCrimeLeft) // like Held, Clip and Magazine for the weapon in his left hand
FIELD(TrueCrimeLeftClip)
FIELD(TrueCrimeLeftRoom)
FIELD(TrueCrimeStance) // the way he fights, from 1, or 0 with a weapon
FIELD(TrueCrimeSides) // the damage of the car in front, behind, left and right, the first one lowest, with 250 for all of it
FIELD(TrueCrimeGood) // the points of a good cop and of a bad one
FIELD(TrueCrimeBad)
FIELD(TrueCrimeSouth) // how much crime there is in the first ten of the precincts, from 0 to 3, two bits for each and the first one lowest
FIELD(TrueCrimeNorth) // in the others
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
FIELD(TormentedLenses) // the lenses in the camera, four bits each with the first lowest and 15 for none, and from bit 12 on how many can be there
FIELD(TormentedOrbs) // how many orbs of spirit the camera can hold for its lenses
FIELD(TormentedSpirit) // what they hold, 100 for each
FIELD(TormentedCandle) // what is left of the candle, from 4 to 1, or 0 without one that burns
FIELD(TormentedFlash) // how many flashes Rei has left, or -1
FIELD(TormentedStone) // what is left in Miku's stone, in thousandths, or -1
// Stuntman. Scene is a StuntmanPoster, Level which scene of the film or which of the driving games it is, from 1, and Event a
// StuntmanTest in a driving game. Throttle is the bow in the dial and Condition what is left of the car, both in thousandths.
// Shown has the bits of StuntmanDisplay, LapTime is the clock, and TimeLeft what counts down. Score is
// how much of the scene is done, in percent. Gate and Gates are tokens in a game with those. Points has the stunts, and from
// STUNTMAN_NAME_AT on the scene's name.
FIELD(StuntmanStunts) // how many the scene has
FIELD(StuntmanNeeded) // how much of it has to be done, in percent
FIELD(StuntmanSign) // what the game has in its upper right corner, as in Points
FIELD(StuntmanPenalty) // the seconds that the driver has lost
FIELD(StuntmanLap) // since the start of this lap
// Magna Carta: Tears of Blood. Members is how many are in Points. Scene is the number of the picture of the small map, or 0. East
// and North are the player's place on it, to the right and down in sixteenths of its dots, and Facing goes clockwise from its upper
// edge. In a fight there is no map.
FIELD(MagnaTurn) // how many quarters of a circle the game turns the map, clockwise
FIELD(MagnaChi) // how much there is of each of the eight elements, four bits for each and the first one lowest, or -1 in a place without any
FIELD(MagnaLead) // the party's gauge for leadership in a fight, in thousandths, and what one turn takes of it
FIELD(MagnaLeadCost)
FIELD(MagnaFoeLead) // the same for the other side
FIELD(MagnaFoeLeadCost)
// Ultimate Spider-Man. This, Face and Foe are the numbers of portraits, or 0, and all health is in thousandths.
FIELD(Partner)
// Shadow of the Colossus, all in thousandths. Points holds places on the game's map in decimetres (east high,
// north low). First the horse if Nearby is 1, then a place for each colossus whose bit is set in Beaten.
FIELD(ColossusCharge) // how strong a stab or an arrow would be now, or 0. The game can leave it at 1000 when he prepares neither
FIELD(ColossusStab) // how strong the stab was that the game's gauge still flashes for, or 0
FIELD(ColossusFlash) // how bright that flash is now
FIELD(Points)
