package com.armsx2.ui.ps2

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.util.Log
import java.io.File
import java.util.concurrent.locks.LockSupport
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.tanh

/**
 * The PS2 menu's own music, played live from the BIOS as its sound driver plays it: the main theme
 * (SNDWARNS) under the main menu, the Browser and PS2 Mode's in-game menu, and System
 * Configuration's (SNDCLOKS) there; both on the SNDBOOT instrument bank, each an intro and then a
 * loop back to its loop mark for ever (NRPN 20 and 30, as the sequences carry them). A five-minute
 * loop is too long to render up front, so it is synthesised a block at a time on its own thread.
 * It has its own switch and volume, as PS2 Mode does not show the library music's.
 */
object Ps2Music {
    enum class Theme(val resource: String) { MENU("SNDWARNS"), CLOCK("SNDCLOKS") }

    private const val ENABLED_KEY = "ps2.music"
    private const val VOLUME_KEY = "ps2.musicVolume"

    /** PS2 Mode's own music switch and volume (System Configuration, Library): on, at half, to begin with. */
    val enabled = androidx.compose.runtime.mutableStateOf(
        runCatching { com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean(ENABLED_KEY, true) }.getOrDefault(true))
    val volumePercent = androidx.compose.runtime.mutableIntStateOf(
        runCatching { com.armsx2.runtime.MainActivityRuntime.prefs.getInt(VOLUME_KEY, 50) }.getOrDefault(50))

    fun setEnabled(on: Boolean) {
        enabled.value = on
        com.armsx2.runtime.MainActivityRuntime.prefs.edit().putBoolean(ENABLED_KEY, on).apply()
        // Off silences what plays; on brings back what the screen showing asked for (the Browser's
        // main theme), which nothing else would ask for again until another screen did.
        if (!on) silence() else wanted?.let { play(it) }
    }

    fun setVolume(percent: Int) {
        volumePercent.intValue = percent.coerceIn(0, 100)
        com.armsx2.runtime.MainActivityRuntime.prefs.edit().putInt(VOLUME_KEY, volumePercent.intValue).apply()
    }

    @Volatile private var biosFile: File? = null
    private var player: Player? = null
    @Volatile private var foreground = true

    /** The BIOS whose music plays; PS2 Mode sets it as it starts. */
    fun setBios(file: File) { biosFile = file }

    /** The theme the screen showing wants, music on or off (null: none, as after [stop]). */
    @Volatile private var wanted: Theme? = null

    /** Plays [theme], fading over from whatever plays now; nothing changes if it already plays. */
    @Synchronized
    fun play(theme: Theme) {
        wanted = theme
        val bios = biosFile ?: return
        if (!enabled.value) { silence(); return }
        val now = player
        if (now != null && now.theme == theme && !now.ending) {
            // Held where it was (a game ran, the pause menu closed): it goes on from there.
            if (now.holding) now.hold(false)
            return
        }
        now?.end()
        player = Player(theme, bios).also { it.start() }
    }

    /**
     * Fades out and keeps its place, silent, to go on from there when its theme plays again: a game
     * started or resumed, the pause menu opened again, the game left for the Browser.
     */
    @Synchronized
    fun hold() {
        player?.let { if (!it.ending && !it.holding) it.hold(true) }
    }

    /** Fades out and stops: no screen wants music now. */
    @Synchronized
    fun stop() {
        wanted = null
        silence()
    }

    /** Fades out what plays, keeping what is wanted for when the music is switched on again. */
    @Synchronized
    private fun silence() {
        player?.end()
        player = null
    }

    /** The app went to the background or came back: the music holds and goes on. */
    fun setForeground(fg: Boolean) {
        foreground = fg
        player?.let { LockSupport.unpark(it) }
    }

    private class Note(val start: Double, val length: Double, val key: Int, val vel: Int, val program: Int, val vol: Int, val pan: Int)

    /** One sequence as notes in seconds, with its loop marks (loopEnd <= 0: it does not loop). */
    private class Song(val notes: List<Note>, val loopStart: Double, val loopEnd: Double, val end: Double)

    private fun parse(sq: ByteArray): Song {
        val res = Ps2Bios.u16(sq, 2)
        var bpm = Ps2Bios.u16(sq, 4).coerceAtLeast(1)
        val chProg = IntArray(16); val chVol = IntArray(16) { 100 }; val chPan = IntArray(16) { 64 }
        for (c in 0 until 16) {
            val r = 0x10 + 16 * c
            val ch = sq[r + 1].toInt() and 15
            chProg[ch] = sq[r + 2].toInt() and 0xFF; chVol[ch] = sq[r + 3].toInt() and 0xFF; chPan[ch] = sq[r + 4].toInt() and 0xFF
        }
        class Open(val start: Double, val key: Int, val vel: Int, val prog: Int, val vol: Int, val pan: Int)
        // A key struck again while it still sounds sounds twice, as the sound library gives each its own voice.
        val held = HashMap<Int, MutableList<Open>>()
        val notes = ArrayList<Note>()
        var loopStart = 0.0; var loopEnd = 0.0
        var pos = 0x110; var t = 0.0; var status = 0
        loop@ while (pos < sq.size) {
            if ((sq[pos].toInt() and 0xFF) >= 0x80) { status = sq[pos].toInt() and 0xFF; pos++ }
            if (status == 0xFF) {
                when (sq[pos++].toInt() and 0xFF) {
                    0x51 -> { bpm = Ps2Bios.u16(sq, pos).coerceAtLeast(1); pos += 2 }
                    else -> break@loop
                }
            } else {
                val hi = status and 0xF0; val ch = status and 15
                val d0 = sq[pos].toInt() and 0xFF
                val d1 = if (hi == 0xC0 || hi == 0xD0) 0 else sq[pos + 1].toInt() and 0xFF
                pos += if (hi == 0xC0 || hi == 0xD0) 1 else 2
                when {
                    hi == 0xC0 -> chProg[ch] = d0
                    hi == 0xB0 && d0 == 7 -> chVol[ch] = d1
                    hi == 0xB0 && d0 == 10 -> chPan[ch] = d1
                    hi == 0xB0 && d0 == 99 -> {
                        // The sound library's loop marks: 20 starts the loop, 30 ends it.
                        if (d1 == 20) loopStart = t
                        if (d1 == 30) loopEnd = t
                    }
                    hi == 0x90 && d1 > 0 -> held.getOrPut(ch * 128 + d0) { ArrayList() }.add(Open(t, d0, d1, chProg[ch], chVol[ch], chPan[ch]))
                    hi == 0x80 || hi == 0x90 -> held.remove(ch * 128 + d0)?.forEach { o ->
                        notes += Note(o.start, t - o.start, o.key, o.vel, o.prog, o.vol, o.pan)
                    }
                }
            }
            var delta = 0
            while (pos < sq.size) {
                val c = sq[pos++].toInt() and 0xFF
                delta = (delta shl 7) or (c and 0x7F)
                if (c and 0x80 == 0) break
            }
            t += delta * 60.0 / (bpm * res)
        }
        for (list in held.values) for (o in list) notes += Note(o.start, t - o.start, o.key, o.vel, o.prog, o.vol, o.pan)
        notes.sortBy { it.start }
        return Song(notes, loopStart, loopEnd, t)
    }

    /** A sounding tone: its sample read at [ratio], its SPU envelope stepped a sample at a time. */
    private class Voice(
        val sample: Ps2Sound.Sample, val ratio: Double, val gl: Float, val gr: Float, val wet: Boolean,
        adsr1: Int, adsr2: Int, val keyOff: Int,
    ) {
        var pos = 0.0
        var age = 0
        var done = false
        private val aExp = adsr1 shr 15 and 1; private val aShift = adsr1 shr 10 and 31; private val aStep = 7 - (adsr1 shr 8 and 3)
        private val dShift = adsr1 shr 4 and 15; private val sLevel = ((adsr1 and 15) + 1) * 0x800
        private val sExp = adsr2 shr 15 and 1; private val sDec = adsr2 shr 14 and 1; private val sShift = adsr2 shr 8 and 31
        private val sStep = if (sDec == 1) -8 + (adsr2 shr 6 and 3) else 7 - (adsr2 shr 6 and 3)
        private val rExp = adsr2 shr 5 and 1; private val rShift = adsr2 and 31
        private var level = 0
        private var phase = 0
        private var left = 0
        private var delta = 0

        private fun nextStep() {
            val exp: Int; val dec: Int; val shift: Int; val step: Int
            when (phase) {
                0 -> { exp = aExp; dec = 0; shift = aShift; step = aStep }
                1 -> { exp = 1; dec = 1; shift = dShift; step = -8 }
                2 -> { exp = sExp; dec = sDec; shift = sShift; step = sStep }
                else -> { exp = rExp; dec = 1; shift = rShift; step = -8 }
            }
            var cycles = 1 shl max(0, shift - 11)
            var d = step shl max(0, 11 - shift)
            if (exp == 1 && dec == 0 && level > 0x6000) cycles *= 4
            if (exp == 1 && dec == 1) d = Math.floorDiv(d * level, 0x8000)
            left = cycles; delta = d
        }

        /** The envelope's level for this sample (0..1), then one sample on. */
        fun env(): Float {
            if (phase != 3 && age >= keyOff) { phase = 3; left = 0 }
            if (left <= 0) nextStep()
            val v = level / 32767f
            if (--left <= 0) {
                level = (level + delta).coerceIn(0, 0x7FFF)
                if (phase == 0 && level >= 0x7FFF) phase = 1
                else if (phase == 1 && level <= sLevel) phase = 2
                else if (phase == 3 && level == 0) done = true
            }
            age++
            return v
        }
    }

    /** A small Freeverb-style hall that keeps its state from block to block. */
    private class Reverb {
        private val combs = intArrayOf(1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116)
        private val alls = intArrayOf(556, 441, 341, 225)
        private inner class Side(spread: Int) {
            val cb = combs.map { FloatArray((it + spread) * Ps2Sound.RATE / 44100) }
            val ci = IntArray(combs.size); val cs = FloatArray(combs.size)
            val ab = alls.map { FloatArray((it + spread) * Ps2Sound.RATE / 44100) }
            val ai = IntArray(alls.size)
            fun run(x: Float): Float {
                var out = 0f
                for (k in cb.indices) {
                    val buf = cb[k]; val o = buf[ci[k]]
                    cs[k] = o * 0.8f + cs[k] * 0.2f
                    buf[ci[k]] = x * 0.015f + cs[k] * 0.86f
                    if (++ci[k] >= buf.size) ci[k] = 0
                    out += o
                }
                for (k in ab.indices) {
                    val buf = ab[k]; val b = buf[ai[k]]
                    val o = -out + b
                    buf[ai[k]] = out + b * 0.5f
                    if (++ai[k] >= buf.size) ai[k] = 0
                    out = o
                }
                return out
            }
        }
        private val left = Side(0)
        private val right = Side(23)
        fun l(x: Float) = left.run(x)
        fun r(x: Float) = right.run(x)
    }

    /**
     * The sequence played voice by voice, a sample at a time: notes start as the song reaches them
     * and the song goes back to its loop mark at the loop's end. Each [step] gives the dry mix and
     * what goes to the reverb.
     */
    private class Synth(
        private val song: Song,
        private val programs: Map<Int, Ps2Sound.Program>,
        private val bd: ByteArray,
        private val samples: HashMap<Int, Ps2Sound.Sample>,
    ) {
        private val rate = Ps2Sound.RATE
        private val voices = ArrayList<Voice>()
        private val loops = song.loopEnd > song.loopStart
        private var t = 0.0
        private var next = 0
        val out = FloatArray(4)
        /** False once a song with no loop has played out. */
        var playing = true
            private set

        fun step() {
            out[0] = 0f; out[1] = 0f; out[2] = 0f; out[3] = 0f
            while (next < song.notes.size && song.notes[next].start <= t) {
                val note = song.notes[next++]
                val prog = programs[note.program] ?: continue
                for (tone in prog.tones) {
                    if (note.key !in tone.kmin..tone.kmax) continue
                    val s = samples.getOrPut(tone.addr) { Ps2Sound.decode(bd, tone.addr) }
                    val ratio = Ps2Sound.PS1_SCALE * 2.0.pow((note.key - tone.root + tone.fine / 128.0) / 12.0)
                    val g = (note.vel / 127f) * (tone.vol / 127f) * (prog.vol / 127f) * (note.vol / 127f)
                    val (pl, pr) = Ps2Sound.panGains(((tone.pan - 64) + (prog.pan - 64) + note.pan).toFloat())
                    voices += Voice(s, ratio, pl * g, pr * g, tone.reverb, tone.adsr1, tone.adsr2, (note.length * rate).toInt())
                }
            }
            var i = 0
            while (i < voices.size) {
                val v = voices[i]
                val s = v.sample
                val len = s.pcm.size
                if (v.done || len < 2 || (s.loop < 0 && v.pos >= len - 1)) { voices.removeAt(i); continue }
                var p = v.pos
                if (s.loop >= 0 && p >= s.loop) p = s.loop + (p - s.loop) % max(1, len - s.loop)
                val k = p.toInt(); val f = (p - k).toFloat()
                val j = if (k + 1 >= len) (if (s.loop >= 0) s.loop else len - 1) else k + 1
                val x = (s.pcm[k] * (1 - f) + s.pcm[j] * f) * v.env()
                out[0] += x * v.gl; out[1] += x * v.gr
                if (v.wet) { out[2] += x * v.gl; out[3] += x * v.gr }
                v.pos += v.ratio
                i++
            }
            t += 1.0 / rate
            if (loops && t >= song.loopEnd) {
                t = song.loopStart + (t - song.loopEnd)
                next = song.notes.indexOfFirst { it.start >= song.loopStart }.coerceAtLeast(0)
            } else if (!loops && t > song.end + 8.0) {
                playing = false
            }
        }
    }

    /** How long a hold waits before the music starts to fade (a pause menu closing as its game closes). */
    private const val HOLD_GRACE_NS = 400_000_000L

    private class Player(val theme: Theme, val bios: File) : Thread("ps2-music") {
        @Volatile var ending = false
        /**
         * When it is to fade out and wait where the song is ([Ps2Music.hold]), System.nanoTime, or 0.
         * A moment's grace first: a game closed from the pause menu closes the menu (hold) and then
         * the game (play again), and the music should flow on through that, not dip.
         */
        @Volatile private var holdFrom = 0L
        val holding: Boolean get() = holdFrom != 0L
        private val held: Boolean get() = holdFrom != 0L && System.nanoTime() >= holdFrom

        fun end() {
            ending = true
            LockSupport.unpark(this)
        }

        fun hold(on: Boolean) {
            holdFrom = if (on) System.nanoTime() + HOLD_GRACE_NS else 0L
            LockSupport.unpark(this)
        }

        override fun run() {
            runCatching { play() }.onFailure { Log.w(Ps2View.TAG, "PS2 music", it) }
        }

        private fun play() {
            val rom = Ps2Bios.open(bios) ?: return
            val hd = rom.resource("SNDIMAGE", "SNDBOOTH") ?: return
            val bd = rom.resource("SNDIMAGE", "SNDBOOTB") ?: return
            val sq = rom.resource("SNDIMAGE", theme.resource) ?: return
            val programs = Ps2Sound.programs(hd)
            val song = parse(sq)
            if (song.notes.isEmpty()) return
            val samples = HashMap<Int, Ps2Sound.Sample>()
            val rate = Ps2Sound.RATE
            // How loud it is: its first 30 seconds played through once, unheard, and the mix scaled
            // so its loudest moment comes to 0.9, as the boot's music and the menu's sounds are.
            val master = run {
                val probe = Synth(song, programs, bd, samples)
                val reverb = Reverb()
                var most = 1e-4f
                var n = 0
                while (n < rate * 30 && probe.playing && !ending) {
                    probe.step()
                    val o = probe.out
                    most = max(most, max(kotlin.math.abs(o[0] + 0.45f * reverb.l(o[2])), kotlin.math.abs(o[1] + 0.45f * reverb.r(o[3]))))
                    n++
                }
                (0.9f / most).coerceIn(0.25f, 12f)
            }
            if (ending) return
            val block = 1024
            val minBuf = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT)
            val track = AudioTrack.Builder()
                .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setAudioFormat(AudioFormat.Builder().setSampleRate(rate).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setBufferSizeInBytes(max(minBuf, block * 4 * 4))
                .build()
            try {
                track.play()
                val synth = Synth(song, programs, bd, samples)
                val reverb = Reverb()
                val pcm = ShortArray(block * 2)
                var gain = 0f
                val fadeStep = 1f / (1.5f * rate) // a second and a half in or out
                while (true) {
                    if (!foreground && !ending) {
                        track.pause()
                        while (!foreground && !ending) LockSupport.park(this)
                        track.play()
                    }
                    // Held: once faded out, the track waits where the song is until it is asked on.
                    if (held && !ending && gain <= 0f) {
                        track.pause()
                        while (holding && !ending) LockSupport.park(this)
                        if (ending) return
                        track.play()
                    }
                    val volume = volumePercent.intValue.coerceIn(0, 100) / 100f
                    for (n in 0 until block) {
                        synth.step()
                        val o = synth.out
                        gain = if (ending || held) max(0f, gain - fadeStep) else min(1f, gain + fadeStep)
                        val ol = tanh((o[0] + 0.45f * reverb.l(o[2])) * master) * gain * volume
                        val or = tanh((o[1] + 0.45f * reverb.r(o[3])) * master) * gain * volume
                        pcm[n * 2] = (ol * 32767f).toInt().coerceIn(-32768, 32767).toShort()
                        pcm[n * 2 + 1] = (or * 32767f).toInt().coerceIn(-32768, 32767).toShort()
                    }
                    track.write(pcm, 0, pcm.size)
                    if (ending && gain <= 0f) return
                    if (!synth.playing) return
                }
            } finally {
                runCatching { track.pause(); track.flush(); track.release() }
            }
        }
    }
}
