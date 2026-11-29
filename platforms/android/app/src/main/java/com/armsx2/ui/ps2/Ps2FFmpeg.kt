package com.armsx2.ui.ps2

import android.graphics.Bitmap
import android.view.Surface

/**
 * FFmpeg for what Android's own player cannot play, in PS2 Mode's CD Player and DVD player only
 * (libps2media, src/main/cpp/ps2media; ported from ARMSX3's XMB Mode). A film in an AVI, WMV or VOB,
 * or one with sound the phone has no decoder for, plays in a [Player] onto the DVD player's screen;
 * a song in ALAC, AIFF or WMA is decoded to a WAV the CD Player plays ([Ps2DecodedSongs]).
 * [available] is false in a build without it (FFmpeg could not be built there), and the players
 * then list only what Android plays.
 */
internal object Ps2FFmpeg {
    private val loaded = runCatching { System.loadLibrary("ps2media") }.isSuccess
    private val main = android.os.Handler(android.os.Looper.getMainLooper())

    /** True when this build has the library. */
    val available: Boolean get() = loaded

    /** A film playing: its own threads decode it, show its pictures on time and play its sound. */
    class Player internal constructor(private var handle: Long) {
        enum class State { PLAYING, PAUSED, ENDED, FAILED }

        private fun command(what: Int, arg: Long = 0L): Long = if (handle != 0L) nativeCommand(handle, what, arg) else -1L

        fun play() { command(PLAY) }
        fun pause() { command(PAUSE) }
        fun seek(ms: Long) { command(SEEK, ms) }
        /** DVD Volume, in percent. */
        fun volume(percent: Int) { command(VOLUME, percent.toLong()) }
        val position: Long get() = command(POSITION).coerceAtLeast(0L)
        val duration: Long get() = command(DURATION).coerceAtLeast(0L)
        /** The picture's shape on screen (its pixels' own shape applied). */
        val width: Int get() = command(WIDTH).toInt()
        val height: Int get() = command(HEIGHT).toInt()
        val state: State
            get() = when (command(STATE)) {
                0L -> State.PLAYING
                1L -> State.PAUSED
                2L -> State.ENDED
                else -> State.FAILED
            }

        /**
         * Stopped and let go, off the main thread (it waits for a read from a slow drive to end; its
         * sound goes quiet at once); [onClosed] on the main thread once it no longer draws.
         */
        fun close(onClosed: () -> Unit = {}) {
            val h = handle
            handle = 0L
            if (h == 0L) {
                onClosed()
                return
            }
            Thread({
                nativeClose(h)
                main.post(onClosed)
            }, "ps2-ffmpeg-close").start()
        }
    }

    /**
     * [path] (a file, or /proc/self/fd/N for a document) playing onto [surface] from [startMs], its
     * sound in the first of [languages] (ISO 639 codes, comma separated) it has; null when nothing in
     * it plays. Blocking (it reads the file's index): IO thread.
     */
    fun open(path: String, surface: Surface, startMs: Long, languages: String): Player? {
        if (!loaded) return null
        val h = runCatching { nativeOpen(path, surface, startMs, languages) }.getOrDefault(0L)
        return if (h != 0L) Player(h) else null
    }

    /** The song at [input] as a 16-bit WAV at [output]. Slow: IO thread. */
    fun decodeSong(input: String, output: String): Boolean =
        loaded && runCatching { nativeDecodeSong(input, output) }.getOrDefault(false)

    /** A song's own title and track number from its tags (blank and 0 where it has none); null when FFmpeg cannot read it. Blocking: IO thread. */
    fun tags(path: String): Pair<String, Int>? {
        if (!loaded) return null
        val b = runCatching { nativeTags(path) }.getOrNull() ?: return null
        val parts = String(b, Charsets.UTF_8).split('\u0000')
        return parts.getOrElse(0) { "" }.trim() to (parts.getOrElse(1) { "" }.substringBefore('/').trim().toIntOrNull() ?: 0)
    }

    /** How many sound streams FFmpeg finds in the film at [path]; -1 when it cannot read it. Blocking: IO thread. */
    fun audioStreams(path: String): Int = if (loaded) runCatching { nativeAudioStreams(path) }.getOrDefault(-1) else -1

    /** A picture from the film at [path], [width] wide. Blocking: IO thread. */
    fun thumbnail(path: String, width: Int): Bitmap? {
        if (!loaded) return null
        val a = runCatching { nativeThumbnail(path, width) }.getOrNull() ?: return null
        val w = a[0]; val h = a[1]
        if (w <= 0 || h <= 0 || a.size < 2 + w * h) return null
        return Bitmap.createBitmap(a, 2, w, w, h, Bitmap.Config.ARGB_8888)
    }

    private const val PLAY = 1
    private const val PAUSE = 2
    private const val SEEK = 3
    private const val POSITION = 4
    private const val DURATION = 5
    private const val STATE = 6
    private const val WIDTH = 7
    private const val HEIGHT = 8
    private const val VOLUME = 9

    @JvmStatic private external fun nativeOpen(path: String, surface: Surface, startMs: Long, languages: String): Long
    @JvmStatic private external fun nativeCommand(handle: Long, what: Int, arg: Long): Long
    @JvmStatic private external fun nativeClose(handle: Long)
    @JvmStatic private external fun nativeDecodeSong(input: String, output: String): Boolean
    @JvmStatic private external fun nativeThumbnail(path: String, width: Int): IntArray?
    @JvmStatic private external fun nativeAudioStreams(path: String): Int
    @JvmStatic private external fun nativeTags(path: String): ByteArray?
}
