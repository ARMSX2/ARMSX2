// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import androidx.annotation.Keep

/** The items of a game's own display that gauges can draw in their place: GamePanels::Item, in its order. */
internal enum class Item {
    Map, Speed, Rank, Lap, Times, Health, Stamina, Weapon, Foe, Money, Adrenaline, HeroPoints, Wanted, Clock,
    Ammunition, Heat, Energy, Magic, Rage, Size, Goal, Camouflage, Party, Compass, Turns, Altitude, Score, Style, Crew, Other,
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
    private val data = MarkerFrame(v)
    val east = data.east(index)
    val north = data.north(index)
    val color = data.colour(index) or (255 shl 24)
    val near = data.near(index)
    val hasIcon = !data.plain(index)
    val icon = data.icon(index)
    val size = data.size(index)
    private val shape = data.form(index)
    val form get() = MarkerForm.entries[shape]

    companion object {
        const val SIZE = 2
        const val NEAR = 0x80
        const val PLAIN = 0x40
    }
}

/** The emulator's side (platforms/android/app/src/main/cpp/game_panels.cpp). */
@Keep
internal object GamePanelNative {
    /** The bit of the disc's part in what [load] takes and returns. The other parts are textures in memory. */
    const val DISC_PART = 1

    /** The bit of those pictures on the disc that every scene has the same, for a game that has a part of its own for them. */
    const val LASTING_PART = 1 shl 30

    private external fun games(): Array<String>

    /** The emulator's games, in the order of its numbers. It and [PanelGame] are made from the same files in panels/. */
    private val games: List<PanelGame> by lazy {
        val pages = PanelGame.entries.associateBy { it.name }
        val found = games().map { pages[it] ?: error("The emulator has a panel for $it, and the app has no page for it") }
        val without = PanelGame.entries - found.toSet()
        check(without.isEmpty()) { "The app has pages for $without, and the emulator has no panel for them" }
        found
    }

    /** The game that has this number in a frame's [Field.Id]. */
    fun game(id: Int): PanelGame = games.getOrElse(id) { PanelGame.None }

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
