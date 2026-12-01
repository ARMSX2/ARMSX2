package com.armsx2.ui.ps2

import android.content.Context
import android.media.AudioAttributes
import android.media.SoundPool
import android.util.Log
import com.armsx2.MenuSfx
import java.io.File
import java.util.concurrent.ConcurrentHashMap

/**
 * PS2 Mode's menu sounds: the BIOS's own effects from its SNDOSDD bank, played where its menus play
 * them (as the OSD's code calls them): a step up or down is effect 5, a step sideways effect 6,
 * Enter 4, Back 10, an error 11, opening a memory card Enter with the 7 + 8 sweep, and System
 * Configuration's Display panel opens with 2 + 3 and closes with 0 + 1. The app's menu sound switch
 * and volume still apply; the app's own sounds never play in PS2 Mode ([playFor]).
 */
object Ps2Sounds {
    enum class Sfx { CURSOR, DECIDE, CANCEL, OPTION, ERROR, OPEN_CARD, PANEL_OPEN, PANEL_CLOSE }

    /** The pad's last step was sideways: the console steps sideways with effect 6, up and down with 5. */
    @Volatile var sideways = false

    /** Each sound PS2 Mode plays and the BIOS effects it is made of. */
    private val sounds = mapOf(
        "step" to intArrayOf(5), "side" to intArrayOf(6), "enter" to intArrayOf(4), "back" to intArrayOf(10),
        // A memory card entered: the BIOS's card branch plays effects 7 and 8 and nothing else (its
        // code returns after them); Enter's 4 belongs to its other branches.
        "error" to intArrayOf(11), "card" to intArrayOf(7, 8), "open" to intArrayOf(2, 3), "close" to intArrayOf(0, 1),
    )

    @Volatile private var pool: SoundPool? = null
    private val ids = ConcurrentHashMap<String, Int>()
    @Volatile private var loadedFrom: String? = null
    @Volatile private var loadingFrom: String? = null

    /**
     * Renders the effects from [biosFile]'s sound bank once, in the background. Counted as done only
     * once they are in: a load that fails is tried again the next time PS2 Mode starts.
     */
    fun load(context: Context, biosFile: File) {
        val key = biosFile.absolutePath + ":" + biosFile.length()
        if (loadedFrom == key || loadingFrom == key) return
        loadingFrom = key
        val app = context.applicationContext
        Thread({
            runCatching {
                val bios = Ps2Bios.open(biosFile) ?: return@runCatching
                val hd = bios.resource("SNDIMAGE", "SNDOSDDH") ?: return@runCatching
                val bd = bios.resource("SNDIMAGE", "SNDOSDDB") ?: return@runCatching
                val mixes = sounds.mapNotNull { (name, fx) -> Ps2Sound.mixEffects(hd, bd, fx)?.let { name to it } }
                if (mixes.isEmpty()) return@runCatching
                // One gain for all, so each keeps its loudness against the others as on the console;
                // but a memory card's sweep, all between 250 and 500 Hz where a handheld's speakers
                // give little (and some 4 dB under Enter to begin with), is lifted up to twice, short
                // of clipping: it was barely heard.
                val gain = 0.9f / mixes.maxOf { Ps2Sound.peak(it.second) }.coerceAtLeast(1e-6f)
                val cardLift = mixes.firstOrNull { it.first == "card" }
                    ?.let { (0.95f / (Ps2Sound.peak(it.second) * gain).coerceAtLeast(1e-6f)).coerceIn(1f, 2f) } ?: 1f
                val dir = File(app.cacheDir, "ps2-sounds").apply { mkdirs() }
                val p = SoundPool.Builder().setMaxStreams(6).setAudioAttributes(
                    AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build(),
                ).build()
                val fresh = HashMap<String, Int>()
                for ((name, mix) in mixes) {
                    val f = File(dir, "$name.wav")
                    Ps2Sound.writeWav(f, Ps2Sound.toPcm(mix, if (name == "card") gain * cardLift else gain))
                    fresh[name] = p.load(f.absolutePath, 1)
                }
                // The new pool and its ids together, then the old pool goes.
                val old = pool
                pool = p
                ids.clear()
                ids.putAll(fresh)
                old?.release()
                loadedFrom = key
            }.onFailure { Log.w(Ps2View.TAG, "BIOS menu sounds", it) }
            loadingFrom = null
        }, "ps2-sfx").start()
    }

    fun play(sfx: Sfx) {
        if (!MenuSfx.enabled.value) return
        val name = when (sfx) {
            Sfx.CURSOR -> if (sideways) "side" else "step"
            Sfx.DECIDE, Sfx.OPTION -> "enter"
            Sfx.CANCEL -> "back"
            Sfx.ERROR -> "error"
            Sfx.OPEN_CARD -> "card"
            Sfx.PANEL_OPEN -> "open"
            Sfx.PANEL_CLOSE -> "close"
        }
        playNamed(name)
    }

    /**
     * One of the app's own sounds while PS2 Mode is up, as the BIOS's: a step is a step, a choice
     * Enter, a popup or the sleep chime the panel's sweeps, a slider or a page turned a step sideways.
     */
    fun playFor(event: MenuSfx.Event) {
        val name = when (event) {
            MenuSfx.Event.NAV -> if (sideways) "side" else "step"
            MenuSfx.Event.SELECT, MenuSfx.Event.SUBMENU, MenuSfx.Event.MENU_OPEN, MenuSfx.Event.RESET,
            MenuSfx.Event.TOGGLE_ON, MenuSfx.Event.TOGGLE_OFF -> "enter"
            MenuSfx.Event.BACK -> "back"
            MenuSfx.Event.SLIDER, MenuSfx.Event.PAGE -> "side"
            MenuSfx.Event.POPUP_OPEN, MenuSfx.Event.WAKE -> "open"
            MenuSfx.Event.POPUP_CLOSE, MenuSfx.Event.SLEEP -> "close"
        }
        playNamed(name)
    }

    /** Only ever the BIOS's own: until they are ready, nothing (never the app's sounds in PS2 Mode). */
    private fun playNamed(name: String) {
        val p = pool ?: return
        val id = ids[name] ?: return
        val v = MenuSfx.volumePercent.value.coerceIn(0, 100) / 100f
        p.play(id, v, v, 1, 0, 1f)
    }
}
