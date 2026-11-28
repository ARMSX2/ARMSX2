package com.armsx2.ui.ps2

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.sin

/**
 * The PS2 menu's own sound, played from the BIOS's sound data: the boot music (a sequence played on
 * the SNDBOOT instrument bank) and the menu effects (the SNDOSDD bank). The BIOS sound driver is a
 * port of Sony's PS1 sound library, so the data is that library's: SPU2 ADPCM sample bodies, a bank
 * header of programs and tones, and MIDI-like sequences.
 *
 * Rendered to 48 kHz stereo PCM once, then played with an AudioTrack.
 */
object Ps2Sound {
    const val RATE = 48000

    /**
     * The BIOS's sound driver keeps the PS1's pitch scale (0x1000 = 44.1 kHz) and converts every
     * pitch to the SPU2's (0x1000 = 48 kHz) by x 44100 / 48000: a tone's root note, and an effect's
     * stored pitch, play at 44.1 kHz.
     */
    const val PS1_SCALE = 44100.0 / 48000.0
    private val COEF = arrayOf(intArrayOf(0, 0), intArrayOf(60, 0), intArrayOf(115, -52), intArrayOf(98, -55), intArrayOf(122, -60))

    internal class Sample(val pcm: FloatArray, val loop: Int)  // loop < 0: one-shot

    /** ADPCM sample starting at byte [addr]; looped samples restart at their loop-start block. */
    internal fun decode(body: ByteArray, addr: Int): Sample {
        var out = FloatArray(28 * 256)
        var n = 0
        var s1 = 0; var s2 = 0; var loop = -1; var pos = addr
        while (pos + 16 <= body.size) {
            val shift = body[pos].toInt() and 15
            val filt = (body[pos].toInt() shr 4) and 7
            val flags = body[pos + 1].toInt() and 0xFF
            if (flags and 4 != 0 && loop < 0) loop = n
            val f0 = if (filt < 5) COEF[filt][0] else 0
            val f1 = if (filt < 5) COEF[filt][1] else 0
            if (n + 28 > out.size) out = out.copyOf(out.size * 2)
            for (k in 2 until 16) {
                val b = body[pos + k].toInt() and 0xFF
                for (half in 0..1) {
                    val nib = if (half == 0) b and 15 else b shr 4
                    var v = (if (nib >= 8) nib - 16 else nib) shl 12
                    v = (v shr shift) + ((s1 * f0 + s2 * f1) shr 6)
                    v = v.coerceIn(-32768, 32767)
                    s2 = s1; s1 = v
                    out[n++] = v / 32768f
                }
            }
            pos += 16
            if (flags and 1 != 0) return Sample(out.copyOf(n), if (flags and 2 != 0) max(loop, 0) else -1)
        }
        return Sample(out.copyOf(n), -1)
    }

    /** The SPU envelope per output sample, released at [keyOff]; ends early once silent. */
    private fun envelope(adsr1: Int, adsr2: Int, keyOff: Int, limit: Int): FloatArray {
        val aExp = adsr1 shr 15 and 1; val aShift = adsr1 shr 10 and 31; val aStep = 7 - (adsr1 shr 8 and 3)
        val dShift = adsr1 shr 4 and 15; val sLevel = ((adsr1 and 15) + 1) * 0x800
        val sExp = adsr2 shr 15 and 1; val sDec = adsr2 shr 14 and 1; val sShift = adsr2 shr 8 and 31
        val sStep = if (sDec == 1) -8 + (adsr2 shr 6 and 3) else 7 - (adsr2 shr 6 and 3)
        val rExp = adsr2 shr 5 and 1; val rShift = adsr2 and 31
        val out = FloatArray(limit)
        var level = 0; var phase = 0; var n = 0
        while (n < limit) {
            if (phase != 3 && n >= keyOff) phase = 3
            val exp: Int; val dec: Int; val shift: Int; val step: Int
            when (phase) {
                0 -> { exp = aExp; dec = 0; shift = aShift; step = aStep }
                1 -> { exp = 1; dec = 1; shift = dShift; step = -8 }
                2 -> { exp = sExp; dec = sDec; shift = sShift; step = sStep }
                else -> { exp = rExp; dec = 1; shift = rShift; step = -8 }
            }
            var cycles = 1 shl max(0, shift - 11)
            var delta = step shl max(0, 11 - shift)
            if (exp == 1 && dec == 0 && level > 0x6000) cycles *= 4
            if (exp == 1 && dec == 1) delta = Math.floorDiv(delta * level, 0x8000)
            var run = min(cycles, limit - n)
            if (phase != 3) run = min(run, keyOff - n)
            val v = level / 32767f
            for (k in 0 until run) out[n + k] = v
            n += run
            if (run < cycles) continue
            level = (level + delta).coerceIn(0, 0x7FFF)
            if (phase == 0 && level >= 0x7FFF) phase = 1
            else if (phase == 1 && level <= sLevel) phase = 2
            else if (phase == 3 && level == 0) return out.copyOf(n)
        }
        return out
    }

    /** Adds one voice into [mixL]/[mixR] from [start], resampled by [ratio] (1 = 48 kHz). */
    private fun voice(s: Sample, ratio: Double, env: FloatArray, gl: Float, gr: Float, mixL: FloatArray, mixR: FloatArray, start: Int) {
        val len = s.pcm.size
        if (len < 2) return
        var pos = 0.0
        val span = if (s.loop >= 0) max(1, len - s.loop) else 0
        for (n in env.indices) {
            val o = start + n
            if (o >= mixL.size) break
            if (s.loop < 0 && pos >= len - 1) break
            var p = pos
            if (s.loop >= 0 && p >= s.loop) p = s.loop + (p - s.loop) % span
            val i = p.toInt()
            val f = (p - i).toFloat()
            val j = if (i + 1 >= len) (if (s.loop >= 0) s.loop else len - 1) else i + 1
            val v = (s.pcm[i] * (1 - f) + s.pcm[j] * f) * env[n]
            mixL[o] += v * gl; mixR[o] += v * gr
            pos += ratio
        }
    }

    internal fun panGains(p: Float): Pair<Float, Float> {
        val a = p.coerceIn(0f, 127f) / 127f * (PI / 2)
        return Pair(cos(a).toFloat(), sin(a).toFloat())
    }

    internal class Tone(val root: Int, val fine: Int, val addr: Int, val adsr1: Int, val adsr2: Int,
                       val vol: Int, val pan: Int, val kmin: Int, val kmax: Int, val reverb: Boolean)
    internal class Program(val vol: Int, val pan: Int, val tones: List<Tone>)

    /** The music bank: program table at the u32 at +0x10; program p's offset at table+2+2p. */
    internal fun programs(hd: ByteArray): Map<Int, Program> {
        val table = Ps2Bios.u32(hd, 0x10)
        val count = Ps2Bios.u16(hd, table)
        val out = HashMap<Int, Program>()
        for (p in 0..count) {
            val off = Ps2Bios.u16(hd, table + 2 + 2 * p)
            if (off == 0xFFFF) continue
            val base = table + off
            val n = (hd[base].toInt() and 0x7F) + 1
            val tones = (0 until n).map { t ->
                val r = base + 8 + 16 * t
                Tone(root = hd[r + 2].toInt() and 0xFF, fine = hd[r + 3].toInt(),
                    addr = Ps2Bios.u16(hd, r + 4) * 8, adsr1 = Ps2Bios.u16(hd, r + 6), adsr2 = Ps2Bios.u16(hd, r + 8),
                    vol = hd[r + 11].toInt() and 0xFF, pan = hd[r + 12].toInt() and 0xFF,
                    kmin = hd[r + 13].toInt() and 0xFF, kmax = hd[r + 14].toInt() and 0xFF,
                    reverb = (hd[r + 15].toInt() and 0x80) != 0)
            }
            out[p] = Program(hd[base + 1].toInt() and 0xFF, hd[base + 2].toInt() and 0xFF, tones)
        }
        return out
    }

    /**
     * Renders a sequence (SSsq: ticks per quarter at +2, BPM at +4, 16 channel records of 16 bytes
     * {0, channel, program, volume, pan, ...} at +0x10, events at +0x110, each MIDI event followed by
     * its delta-time; FF 51 carries a 2-byte BPM, FF 2F ends) on a music bank.
     */
    fun renderSequence(hd: ByteArray, bd: ByteArray, sq: ByteArray, limitSec: Double = 1e9): ShortArray {
        val progs = programs(hd)
        val res = Ps2Bios.u16(sq, 2)
        var bpm = Ps2Bios.u16(sq, 4).coerceAtLeast(1)
        val chProg = IntArray(16); val chVol = IntArray(16) { 100 }; val chPan = IntArray(16) { 64 }
        for (c in 0 until 16) {
            val r = 0x10 + 16 * c
            val ch = sq[r + 1].toInt() and 15
            chProg[ch] = sq[r + 2].toInt() and 0xFF; chVol[ch] = sq[r + 3].toInt() and 0xFF; chPan[ch] = sq[r + 4].toInt() and 0xFF
        }
        class Note(val t: Double, val key: Int, val vel: Int, val tone: Tone, val prog: Program, val vol: Int, val pan: Int) { var off = -1.0 }
        val notes = ArrayList<Note>()
        val held = HashMap<Int, MutableList<Note>>()
        var pos = 0x110; var t = 0.0; var status = 0
        loop@ while (pos < sq.size && t < limitSec) {
            if ((sq[pos].toInt() and 0xFF) >= 0x80) { status = sq[pos].toInt() and 0xFF; pos++ }
            if (status == 0xFF) {
                val type = sq[pos++].toInt() and 0xFF
                when (type) {
                    0x51 -> { bpm = Ps2Bios.u16(sq, pos).coerceAtLeast(1); pos += 2 }
                    0x2F -> break@loop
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
                    hi == 0x90 && d1 > 0 -> progs[chProg[ch]]?.let { prog ->
                        for (tone in prog.tones) if (d0 in tone.kmin..tone.kmax) {
                            val n = Note(t, d0, d1, tone, prog, chVol[ch], chPan[ch])
                            notes += n
                            held.getOrPut(ch * 128 + d0) { ArrayList() }.add(n)
                        }
                    }
                    hi == 0x80 || hi == 0x90 -> held.remove(ch * 128 + d0)?.forEach { it.off = t }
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
        val end = min(t, limitSec)
        val total = ((end + 6.0) * RATE).toInt()
        val dryL = FloatArray(total); val dryR = FloatArray(total)
        val wetL = FloatArray(total); val wetR = FloatArray(total)
        val samples = HashMap<Int, Sample>()
        for (n in notes) {
            val s = samples.getOrPut(n.tone.addr) { decode(bd, n.tone.addr) }
            val start = (n.t * RATE).toInt()
            if (start >= total) continue
            val offAt = (((if (n.off >= 0) n.off else end) - n.t) * RATE).toInt()
            val env = envelope(n.tone.adsr1, n.tone.adsr2, offAt, min(total - start, offAt + 8 * RATE))
            val ratio = PS1_SCALE * 2.0.pow((n.key - n.tone.root + n.tone.fine / 128.0) / 12.0)
            val gain = (n.vel / 127f) * (n.tone.vol / 127f) * (n.prog.vol / 127f) * (n.vol / 127f)
            val (gl, gr) = panGains(((n.tone.pan - 64) + (n.prog.pan - 64) + n.pan).toFloat())
            voice(s, ratio, env, gl * gain, gr * gain, dryL, dryR, start)
            if (n.tone.reverb) voice(s, ratio, env, gl * gain, gr * gain, wetL, wetR, start)
        }
        reverb(wetL, wetR)
        for (i in 0 until total) { dryL[i] += 0.45f * wetL[i]; dryR[i] += 0.45f * wetR[i] }
        return toPcm(dryL, dryR)
    }

    /**
     * One menu effect from the SNDOSDD bank: the chunk offset at +0x2c points at {u32, u32 last index};
     * effects sit in 64-byte slots from chunk + 0x20, up to three 20-byte voices each
     * {u16 vol L, u16 vol R, u16 pitch (0x1000 = 48 kHz), u16, u16 ADSR1, u16 ADSR2, u16, u16 flags,
     * u32 sample byte offset}.
     */
    fun renderEffect(hd: ByteArray, bd: ByteArray, index: Int): ShortArray? {
        val chunk = Ps2Bios.u32(hd, 0x2C)
        if (chunk <= 0 || chunk + 8 > hd.size) return null
        val last = Ps2Bios.u32(hd, chunk + 4)
        if (index !in 0..last) return null
        val total = (1.6 * RATE).toInt()
        val l = FloatArray(total); val r = FloatArray(total)
        val wl = FloatArray(total); val wr = FloatArray(total)
        val slot = chunk + 0x20 + 64 * index
        for (k in 0 until 3) {
            val v = slot + 20 * k
            if (v + 20 > hd.size || (0 until 20).all { hd[v + it] == (-1).toByte() }) continue
            val vl = (Ps2Bios.u16(hd, v) and 0x7FFF) / 32767f
            val vr = (Ps2Bios.u16(hd, v + 2) and 0x7FFF) / 32767f
            val pitch = Ps2Bios.u16(hd, v + 4)
            val a1 = Ps2Bios.u16(hd, v + 8); val a2 = Ps2Bios.u16(hd, v + 10)
            val rev = Ps2Bios.u16(hd, v + 14) and 0x80 != 0
            val s = decode(bd, Ps2Bios.u32(hd, v + 16))
            val env = envelope(a1, a2, if (s.loop >= 0) (0.3 * RATE).toInt() else total, total)
            voice(s, PS1_SCALE * pitch / 4096.0, env, vl, vr, l, r, 0)
            if (rev) voice(s, PS1_SCALE * pitch / 4096.0, env, vl, vr, wl, wr, 0)
        }
        reverb(wl, wr)
        for (i in 0 until total) { l[i] += 0.35f * wl[i]; r[i] += 0.35f * wr[i] }
        return toPcm(l, r)
    }

    /**
     * Effects from the SNDOSDD bank sounding together, each at its own level from the bank (not
     * normalised, so one effect stays as loud against another as on the console): left and right
     * mixes, or null if the bank has none of them.
     */
    fun mixEffects(hd: ByteArray, bd: ByteArray, indices: IntArray): Pair<FloatArray, FloatArray>? {
        val chunk = Ps2Bios.u32(hd, 0x2C)
        if (chunk <= 0 || chunk + 8 > hd.size) return null
        val last = Ps2Bios.u32(hd, chunk + 4)
        val total = (2.0 * RATE).toInt()
        val l = FloatArray(total); val r = FloatArray(total)
        val wl = FloatArray(total); val wr = FloatArray(total)
        var any = false
        for (index in indices) {
            if (index !in 0..last) continue
            val slot = chunk + 0x20 + 64 * index
            for (k in 0 until 3) {
                val v = slot + 20 * k
                if (v + 20 > hd.size || (0 until 20).all { hd[v + it] == (-1).toByte() }) continue
                val vl = (Ps2Bios.u16(hd, v) and 0x7FFF) / 32767f
                val vr = (Ps2Bios.u16(hd, v + 2) and 0x7FFF) / 32767f
                val pitch = Ps2Bios.u16(hd, v + 4)
                val a1 = Ps2Bios.u16(hd, v + 8); val a2 = Ps2Bios.u16(hd, v + 10)
                val rev = Ps2Bios.u16(hd, v + 14) and 0x80 != 0
                val s = decode(bd, Ps2Bios.u32(hd, v + 16))
                val env = envelope(a1, a2, if (s.loop >= 0) (0.3 * RATE).toInt() else total, total)
                voice(s, PS1_SCALE * pitch / 4096.0, env, vl, vr, l, r, 0)
                if (rev) voice(s, PS1_SCALE * pitch / 4096.0, env, vl, vr, wl, wr, 0)
                any = true
            }
        }
        if (!any) return null
        reverb(wl, wr)
        for (i in 0 until total) { l[i] += 0.35f * wl[i]; r[i] += 0.35f * wr[i] }
        return l to r
    }

    /** The loudest sample of a mix. */
    fun peak(mix: Pair<FloatArray, FloatArray>): Float {
        var p = 0f
        for (i in mix.first.indices) p = max(p, max(kotlin.math.abs(mix.first[i]), kotlin.math.abs(mix.second[i])))
        return p
    }

    /** A mix as 16-bit stereo at [gain], its silent tail cut. */
    fun toPcm(mix: Pair<FloatArray, FloatArray>, gain: Float): ShortArray {
        val (l, r) = mix
        var n = l.size
        while (n > 1 && kotlin.math.abs(l[n - 1]) * gain < 1e-4f && kotlin.math.abs(r[n - 1]) * gain < 1e-4f) n--
        return ShortArray(n * 2).also { o ->
            for (i in 0 until n) {
                o[i * 2] = (l[i] * gain * 32767f).toInt().coerceIn(-32768, 32767).toShort()
                o[i * 2 + 1] = (r[i] * gain * 32767f).toInt().coerceIn(-32768, 32767).toShort()
            }
        }
    }

    /** [pcm] (interleaved stereo at [RATE]) as a WAV file. */
    fun writeWav(file: java.io.File, pcm: ShortArray) {
        val data = pcm.size * 2
        val b = java.nio.ByteBuffer.allocate(44 + data).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put("RIFF".toByteArray()); b.putInt(36 + data); b.put("WAVE".toByteArray())
        b.put("fmt ".toByteArray()); b.putInt(16); b.putShort(1); b.putShort(2); b.putInt(RATE); b.putInt(RATE * 4); b.putShort(4); b.putShort(16)
        b.put("data".toByteArray()); b.putInt(data)
        for (v in pcm) b.putShort(v)
        file.writeBytes(b.array())
    }

    /** A small Freeverb-style hall (comb and all-pass filters), in place. */
    private fun reverb(l: FloatArray, r: FloatArray) {
        val combs = intArrayOf(1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116)
        val alls = intArrayOf(556, 441, 341, 225)
        fun run(x: FloatArray, spread: Int) {
            val input = x.copyOf()
            java.util.Arrays.fill(x, 0f)
            for (c in combs) {
                val len = (c + spread) * RATE / 44100
                val buf = FloatArray(len); var idx = 0; var store = 0f
                for (i in input.indices) {
                    val out = buf[idx]
                    store = out * 0.8f + store * 0.2f
                    buf[idx] = input[i] * 0.015f + store * 0.86f
                    if (++idx >= len) idx = 0
                    x[i] += out
                }
            }
            for (a in alls) {
                val len = (a + spread) * RATE / 44100
                val buf = FloatArray(len); var idx = 0
                for (i in x.indices) {
                    val b = buf[idx]
                    val out = -x[i] + b
                    buf[idx] = x[i] + b * 0.5f
                    if (++idx >= len) idx = 0
                    x[i] = out
                }
            }
        }
        run(l, 0); run(r, 23)
    }

    private fun toPcm(l: FloatArray, r: FloatArray): ShortArray {
        var peak = 1e-6f
        for (i in l.indices) peak = max(peak, max(kotlin.math.abs(l[i]), kotlin.math.abs(r[i])))
        val g = 0.9f / peak
        var n = l.size
        while (n > 1 && kotlin.math.abs(l[n - 1]) * g < 1e-4f && kotlin.math.abs(r[n - 1]) * g < 1e-4f) n--
        return ShortArray(n * 2).also { o ->
            for (i in 0 until n) {
                o[i * 2] = (l[i] * g * 32767f).toInt().coerceIn(-32768, 32767).toShort()
                o[i * 2 + 1] = (r[i] * g * 32767f).toInt().coerceIn(-32768, 32767).toShort()
            }
        }
    }

    /** Plays interleaved stereo PCM once; returns the track so it can be stopped. */
    fun play(pcm: ShortArray, volume: Float = 1f): AudioTrack? = runCatching {
        val track = AudioTrack.Builder()
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setAudioFormat(AudioFormat.Builder().setSampleRate(RATE).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
            .setTransferMode(AudioTrack.MODE_STATIC)
            .setBufferSizeInBytes(pcm.size * 2)
            .build()
        track.write(pcm, 0, pcm.size)
        track.setVolume(volume.coerceIn(0f, 1f))
        track.play()
        track
    }.getOrNull()
}
