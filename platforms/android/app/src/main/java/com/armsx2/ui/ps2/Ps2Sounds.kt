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
 * and volume still apply; until the BIOS's sounds are ready, or without them, the app's own play.
 */
object Ps2Sounds {
    enum class Sfx { CURSOR, DECIDE, CANCEL, OPTION, ERROR, OPEN_CARD, PANEL_OPEN, PANEL_CLOSE }

    /** The pad's last step was sideways: the console steps sideways with effect 6, up and down with 5. */
    @Volatile var sideways = false

    /** Each sound PS2 Mode plays and the BIOS effects it is made of. */
    private val sounds = mapOf(
        "step" to intArrayOf(5), "side" to intArrayOf(6), "enter" to intArrayOf(4), "back" to intArrayOf(10),
        "error" to intArrayOf(11), "card" to intArrayOf(4, 7, 8), "open" to intArrayOf(2, 3), "close" to intArrayOf(0, 1),
    )

    @Volatile private var pool: SoundPool? = null
    private val ids = ConcurrentHashMap<String, Int>()
    @Volatile private var loadedFrom: String? = null

    /** Renders the effects from [biosFile]'s sound bank once, in the background. */
    fun load(context: Context, biosFile: File) {
        val key = biosFile.absolutePath + ":" + biosFile.length()
        if (loadedFrom == key) return
        loadedFrom = key
        val app = context.applicationContext
        Thread({
            runCatching {
                val bios = Ps2Bios.open(biosFile) ?: return@runCatching
                val hd = bios.resource("SNDIMAGE", "SNDOSDDH") ?: return@runCatching
                val bd = bios.resource("SNDIMAGE", "SNDOSDDB") ?: return@runCatching
                val mixes = sounds.mapNotNull { (name, fx) -> Ps2Sound.mixEffects(hd, bd, fx)?.let { name to it } }
                if (mixes.isEmpty()) return@runCatching
                // One gain for all, so each keeps its loudness against the others as on the console.
                val gain = 0.9f / mixes.maxOf { Ps2Sound.peak(it.second) }.coerceAtLeast(1e-6f)
                val dir = File(app.cacheDir, "ps2-sounds").apply { mkdirs() }
                val p = SoundPool.Builder().setMaxStreams(6).setAudioAttributes(
                    AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build(),
                ).build()
                for ((name, mix) in mixes) {
                    val f = File(dir, "$name.wav")
                    Ps2Sound.writeWav(f, Ps2Sound.toPcm(mix, gain))
                    ids[name] = p.load(f.absolutePath, 1)
                }
                pool?.release()
                pool = p
            }.onFailure { Log.w(Ps2View.TAG, "BIOS menu sounds", it) }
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
        val p = pool
        val id = ids[name]
        if (p != null && id != null) {
            val v = MenuSfx.volumePercent.value.coerceIn(0, 100) / 100f
            p.play(id, v, v, 1, 0, 1f)
            return
        }
        MenuSfx.play(
            when (sfx) {
                Sfx.CURSOR -> MenuSfx.Event.NAV
                Sfx.DECIDE, Sfx.OPEN_CARD -> MenuSfx.Event.SELECT
                Sfx.CANCEL -> MenuSfx.Event.BACK
                Sfx.OPTION, Sfx.PANEL_OPEN -> MenuSfx.Event.POPUP_OPEN
                Sfx.ERROR, Sfx.PANEL_CLOSE -> MenuSfx.Event.POPUP_CLOSE
            },
        )
    }
}
