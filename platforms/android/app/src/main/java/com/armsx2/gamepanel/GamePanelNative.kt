// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import androidx.annotation.Keep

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
}

/** The items of a game's own display that gauges can draw in their place: GamePanels::Item, in its order. */
internal enum class Item {
    Map, Speed, Rank, Lap, Times, Health, Stamina, Weapon, Foe, Money, Adrenaline, HeroPoints, Wanted, Clock,
    Ammunition, Heat, Energy, Magic, Rage, Size, Goal, Camouflage, Party, Compass, Other,
}

/** The values of a [GamePanelFrame]: GamePanels::Field, in its order. */
internal enum class Field {
    Id, Valid, Generation, Health, Capacity, Armour, Money, Wanted, Hour, Minute, Vehicle, Speed, Condition, East,
    North, Facing, Clip, Reserve, Magic, MagicCap, Rage, Eyes, Feathers, Stamina, StaminaCap, Camo, Uniform, Face, Heat,
    Energy, Charging, Selected, Weapons, Diameter, StartDiameter, GoalDiameter, Nearby, Scene, Miles, Gear, Revs, RedLine,
    DialEnd, Rank, Cars, Lap, Laps, LapTime, LastLap, BestLap, Shown, Throttle, Brake, Turbo, Boost, Fuel, Tank, Halted,
    GoldTime, SilverTime, BronzeTime, Foe, FoeHealth, FoeCapacity, Beaten, HorseAway, Experience, ExperienceCap, Unexplored,
    Healing, Adrenaline, HeroPoints, Progress, Indoors, InFight, Points,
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
