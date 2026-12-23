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
    SnakeEater(::SnakeEaterGauges),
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
}

/** The items of a game's own display that gauges can draw in their place: GamePanels::Item, in its order. */
internal enum class Item {
    Map, Speed, Rank, Lap, Times, Health, Stamina, Weapon, Foe, Money, Adrenaline, HeroPoints, Wanted, Clock,
    Ammunition, Heat, Energy, Magic, Rage, Size, Goal, Camouflage, Party, Compass, Turns, Other,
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
    OrbsCap, FirstAid, Grenades, PrimaryDone, SecondaryDone, SecondaryAll, SecondaryWanted, Turned, Points,
}

/** One sample of a game's own gauges. */
internal class GamePanelFrame {
    val values = IntArray(Field.Points.ordinal + POINT_COUNT)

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

/** The emulator's side (platforms/android/app/src/main/cpp/game_panels.cpp). */
@Keep
internal object GamePanelNative {
    /** The bit of the disc's part in what [load] takes and returns. The other parts are textures in memory. */
    const val DISC_PART = 1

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

    /** Called by the emulator's side. A street map comes one square at a time, so that it is never in memory twice. */
    fun accept(name: String, width: Int, height: Int, tile: Int, pixels: IntArray) {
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
