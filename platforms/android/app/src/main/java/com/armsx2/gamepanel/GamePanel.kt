// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.content.res.Resources
import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime

/** A page that can draw without a reading, using only the identified disc's pictures. */
internal interface IdleGauges {
    fun Pen.idle(): Boolean
}

/**
 * The gauges of the running game: its last reading, what the drawing remembers from earlier ones, and its pictures.
 * Apart from the panel's window, which is built again at every change of theme or layout and finds all of it here.
 * Used on the UI thread only.
 */
internal object GamePanel {
    private const val PREF_PAGE = "secondScreen.page"
    private const val PREF_MILES = "secondScreen.miles"

    private val main = Handler(Looper.getMainLooper())

    var chosen = GamePanelPage.Gauges
        private set
    var miles = false
        private set
    var paused = false
        private set

    var gauges: GameGauges? = null
        private set
    var frame = GamePanelFrame()
        private set
    var pictures = Pictures(emptyMap())
        private set
    var discToCome = false
        private set

    private var next = GamePanelFrame()
    private var game = 0
    private var generation = 0
    private var scene = 0
    private var drawn = emptySet<Item>()
    private var lastReading = GamePanelRules.NEVER
    private var lastSeen = GamePanelRules.NEVER

    /** Goes up with every change of the drawing. Each view compares it with the one it has drawn. */
    var revision = 0
        private set

    /** The textures the pictures are made from. Those of one scene are kept until the set is complete and none will change. */
    private var textures: Map<String, Bitmap> = emptyMap()
    private val search = PictureSearch()
    private val repainting = Repainting()
    private val mapChange = MapChange<Pictures>()

    /** Stands for the pictures being loaded, so that a load for an earlier scene is told apart; null when there is none. */
    private var loading: Any? = null

    fun loadPreferences() {
        val prefs = MainActivityRuntime.prefs
        chosen = if (prefs.getString(PREF_PAGE, null) == GamePanelPage.Buttons.name) GamePanelPage.Buttons else GamePanelPage.Gauges
        // The phone's own country, not the language ARMSX2 is set to.
        val country = Resources.getSystem().configuration.locales.get(0)?.country.orEmpty()
        miles = prefs.getBoolean(PREF_MILES, GamePanelRules.usesMiles(country))
    }

    fun choose(page: GamePanelPage) {
        chosen = page
        runCatching { MainActivityRuntime.prefs.edit().putString(PREF_PAGE, page.name).apply() }
    }

    fun toggleMiles() {
        miles = !miles
        revision++
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_MILES, miles).apply() }
    }

    fun page(): GamePanelPage = GamePanelRules.page(chosen, lastReading, SystemClock.uptimeMillis())
    fun switch(): GamePanelSwitch = GamePanelRules.switch(chosen, lastReading, lastSeen, SystemClock.uptimeMillis())

    /** Takes the next reading. */
    fun poll() {
        read()
        updateDrawn()
    }

    /** Whether the gauges can be seen now. */
    var onScreen = false
        private set

    /** Says whether a view of the gauges is [visible], and whether its display is [lit]. */
    fun show(visible: Boolean, lit: Boolean) {
        onScreen = visible && lit
        updateDrawn()
    }

    /** Has the game leave out only what the gauges on the screen show. */
    private fun updateDrawn() {
        val items = gauges?.takeIf { onScreen && frame[Field.Valid] != 0 }?.draws(pictures).orEmpty()
        if (items == drawn) return
        drawn = items
        GamePanelNative.draws(items.sumOf { 1 shl it.ordinal })
    }

    private fun read() {
        val state = MainActivityRuntime.eState.value
        if ((state != EmuState.RUNNING && state != EmuState.PAUSED) || !MainActivityRuntime.nativeReady.value) {
            if (gauges != null || lastSeen != GamePanelRules.NEVER) forget()
            return
        }
        val now = SystemClock.uptimeMillis()
        paused = state == EmuState.PAUSED

        GamePanelNative.read(next.values)
        if (next[Field.Id] != 0) lastSeen = now
        if (next[Field.Valid] == 0) {
            // Short gaps keep the last reading on the screen. After a long one the graphs start over.
            val id = next[Field.Id]
            if (id == 0 && gauges is IdleGauges) forget()
            // An identified disc can have its own loading screen before its first reading.
            // Never carry a previous game's reading across a disc change.
            if (id != 0 && id != game) {
                lastReading = GamePanelRules.NEVER
                start(id, next[Field.Generation], next[Field.Scene])
            }
            if (id != game || gauges !is IdleGauges) {
                if (!GamePanelRules.recent(lastReading, now)) gauges?.reset()
                return
            }
            if (frame[Field.Valid] != 0) gauges?.reset()
        }
        // After a menu, a loading screen or a film there can be textures that were not there before.
        if (!GamePanelRules.recent(lastReading, now)) search.again()
        lastReading = now
        if (next[Field.Id] != game || next[Field.Generation] != generation || next[Field.Scene] != scene)
            start(next[Field.Id], next[Field.Generation], next[Field.Scene])
        mapChange.next(frame, next, gauges?.ofMap.orEmpty())?.let {
            pictures = it
            revision++
        }
        if (!next.values.contentEquals(frame.values)) revision++
        frame = next.also { next = frame }
        if (frame[Field.Valid] != 0 && !paused && gauges?.sample(frame, now) == true) revision++
        if (chosen == GamePanelPage.Gauges) loadPictures(now)
        if (discToCome != search.discToCome) {
            discToCome = !discToCome
            revision++
        }
    }

    /** Drops everything of the game's, pictures included. */
    fun forget() {
        start(0, 0, 0)
        gauges = null
        lastReading = GamePanelRules.NEVER
        lastSeen = GamePanelRules.NEVER
        paused = false
    }

    /**
     * Another game, or another moment of the same one after a state load. Then the pictures stay, since their checksums
     * say they are the same ones, and only what is missing is worth another look. A game with pictures of its own for
     * each scene, such as a race track, gives every scene a number.
     */
    private fun start(id: Int, newGeneration: Int, newScene: Int) {
        if (id != game) gauges = GamePanelNative.game(id).gauges?.invoke() else gauges?.reset()
        if (id != game || newScene != scene) {
            val same = gauges.takeIf { id == game }
            textures = same?.let { textures.filterKeys(it::stays) }.orEmpty()
            mapChange.begin(same != null && newGeneration == generation && same.beside(frame[Field.Scene], newScene))
            if (!mapChange.oldStays) pictures = Pictures(textures)
            search.startOver(same?.ofScene ?: -1)
        } else {
            search.again()
        }
        game = id
        generation = newGeneration
        scene = newScene
        // A load still running for the earlier moment stops by itself, perhaps half way through a map, and is dropped.
        loading = null
        repainting.again()
        revision++
    }

    private fun loadPictures(now: Long) {
        val drawing = gauges ?: return
        if (loading != null) return
        val missing = search.due(now, needed = !search.complete && drawing.needed(frame).any { it !in pictures })
        val changed = if (repainting.due(drawing.painted(frame), now)) drawing.changing else 0
        val wanted = missing or changed
        if (wanted == 0) return
        val ticket = Any()
        loading = ticket
        if (missing != 0) search.begin()
        val id = game
        val epoch = generation
        val place = scene
        val before = textures
        val besideOld = mapChange.oldStays
        Thread({
            var left = wanted
            var all = before
            var made: Pictures? = null
            try {
                val receiver = PictureReceiver(drawing)
                left = GamePanelNative.load(id, epoch, place, wanted, receiver)
                // Those that stay may be all that the new scene has for now, and the page needs what is made out of them too.
                if (receiver.textures.isNotEmpty() || receiver.gone.any { it in before } || besideOld) {
                    all = before - receiver.gone + receiver.textures
                    made = Pictures(drawing.pictures(all))
                }
            } catch (e: Throwable) {
                // Out of memory included: the panel draws plain shapes without its pictures.
                android.util.Log.w("ARMSX2", "second screen: pictures failed to load", e)
            }
            main.post {
                if (loading === ticket) {
                    loading = null
                    if (missing != 0) search.end(missing, left and missing, SystemClock.uptimeMillis())
                    if (left and changed != 0) repainting.again()
                    textures = if (search.complete && drawing.changing == 0) all.filterKeys(drawing::stays) else all
                    val all = left and drawing.ofScene == 0
                    if (made != null || mapChange.oldStays) mapChange.loaded(made ?: Pictures(textures), all, search.discToCome)?.let {
                        pictures = it
                        revision++
                    }
                }
            }
        }, "GamePanelPictures").start()
    }
}
