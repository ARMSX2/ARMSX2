package com.armsx2.ui.ps2

import android.util.Base64
import androidx.core.content.edit
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.util.Calendar

/**
 * The console's play history, which its startup builds the towers from: up to 21 games and how many
 * times each was started, kept as the BIOS keeps the history file in a memory card's system folder
 * (BADATA-SYSTEM/history and its regional twins). 22 bytes a game: its boot file's name
 * ("SLUS_209.09"), how many times it was started, which of its six towers stand (a bit each), the
 * one still growing, and the date it was last started.
 *
 * PS2 Mode keeps its own, counted as the console counts a disc it boots, for every game the app
 * starts ([record]). The first time, it takes the history on the memory card in slot 1 (else slot
 * 2), as the console reads it; with none there, the games already played in the app, an hour of play
 * for each start.
 */
object Ps2History {
    const val SLOTS = 21
    private const val SIZE = 22
    private const val KEY = "ps2.history"
    private val SYSTEM_FOLDER = Regex("B[A-Z]DATA-SYSTEM")
    private val SERIAL = Regex("""^([A-Z]{4})[-_]?(\d{3})\.?(\d{2})$""")

    /**
     * A game in the history: started [count] times (127 at most, 63 once all six towers stand),
     * [mask] its towers (bit k for tower k), [shift] the one still growing (7 when none is).
     */
    class Entry(val name: String, val count: Int, val mask: Int, val shift: Int)

    /**
     * Bumped whenever the history changes. A plain counter, not Compose state: the startup reads it
     * on its GL thread, which may be the first to touch this object.
     */
    @Volatile
    var revision = 0
        private set

    private var data: ByteArray? = null
    private val random = java.util.Random()

    /** The 21 places in order, null where no game is. */
    @Synchronized
    fun entries(): List<Entry?> {
        val d = bytes()
        return (0 until SLOTS).map { k ->
            val o = k * SIZE
            if (d[o].toInt() == 0) null
            else Entry(
                String(d, o, (0 until 16).firstOrNull { d[o + it].toInt() == 0 } ?: 16, Charsets.US_ASCII),
                d[o + 16].toInt() and 0xFF, d[o + 17].toInt() and 0xFF, d[o + 18].toInt() and 0xFF,
            )
        }
    }

    /** A game was started: counted the way the console counts a disc it boots. */
    @Synchronized
    fun record(serial: String?) {
        val name = bootName(serial) ?: return
        val d = bytes()
        add(d, name, today())
        save(d)
    }

    /**
     * The console's own bookkeeping, as its OSD does it on every boot: a game already there is
     * counted again (and dated today), and on its 14th start and every tenth after it a new tower
     * of its six is set going, at random among those not yet standing; a new game takes an empty
     * place at random, or the place of the game started least (of those, the longest ago).
     */
    private fun add(d: ByteArray, name: String, date: Int) {
        var least = 0
        var leastCount = Int.MAX_VALUE
        var oldest = Int.MAX_VALUE
        var found = false
        for (k in 0 until SLOTS) {
            val o = k * SIZE
            val count = d[o + 16].toInt() and 0xFF
            if (count < leastCount) { leastCount = count; least = k }
            if (count == leastCount) {
                val was = dateAt(d, o)
                if (was < oldest) { oldest = was; least = k }
            }
            if (!named(d, o, name)) continue
            found = true
            putDate(d, o, date)
            val mask = d[o + 17].toInt() and 0xFF
            if (mask and 0x3F == 0x3F) {
                if (count < 0x3F) d[o + 16] = (count + 1).toByte()
                else { d[o + 16] = 0x3F; d[o + 18] = 7 }
            } else {
                val n = minOf(count + 1, 0x7F)
                if (n >= 14 && (n - 14) % 10 == 0) {
                    var r: Int
                    do { r = random.nextInt(6) } while ((mask shr r) and 1 != 0)
                    d[o + 18] = r.toByte()
                    d[o + 17] = (mask or (1 shl r)).toByte()
                }
                d[o + 16] = n.toByte()
            }
        }
        if (found) return
        // Every place holding a game whose towers all stand: the console adds no more.
        if ((0 until SLOTS).all { d[it * SIZE + 18].toInt() == 7 }) return
        val empty = (0 until SLOTS).filter { d[it * SIZE].toInt() == 0 }
        val k = if (empty.isNotEmpty()) empty[random.nextInt(empty.size)] else least
        val o = k * SIZE
        java.util.Arrays.fill(d, o, o + SIZE, 0)
        val bytes = name.toByteArray(Charsets.US_ASCII)
        bytes.copyInto(d, o, 0, minOf(16, bytes.size))
        d[o + 16] = 1
        d[o + 17] = 1
        d[o + 18] = 0
        putDate(d, o, date)
    }

    /** "SLUS-20909" as the disc's boot file names it, "SLUS_209.09"; null for anything else. */
    internal fun bootName(serial: String?): String? =
        SERIAL.find(serial?.trim()?.uppercase().orEmpty())?.let { "${it.groupValues[1]}_${it.groupValues[2]}.${it.groupValues[3]}" }

    private fun named(d: ByteArray, o: Int, name: String): Boolean {
        if (d[o].toInt() == 0) return false
        val bytes = name.toByteArray(Charsets.US_ASCII)
        for (i in 0 until 16) {
            val want = if (i < bytes.size) bytes[i] else 0
            if (d[o + i] != want) return false
            if (want.toInt() == 0) return true
        }
        return true
    }

    /** The day as the console stamps it: years since 2000, the month and the day in 16 bits. */
    private fun stamp(millis: Long): Int {
        val c = Calendar.getInstance().apply { timeInMillis = millis }
        return ((c.get(Calendar.YEAR) - 2000) shl 9) + ((c.get(Calendar.MONTH) + 1) shl 5) + c.get(Calendar.DAY_OF_MONTH)
    }

    private fun today(): Int = stamp(Ps2Clock.now())

    private fun dateAt(d: ByteArray, o: Int): Int = ((d[o + 21].toInt() shl 8) or (d[o + 20].toInt() and 0xFF)).toShort().toInt()

    private fun putDate(d: ByteArray, o: Int, date: Int) {
        d[o + 20] = date.toByte()
        d[o + 21] = (date shr 8).toByte()
    }

    private fun bytes(): ByteArray = data ?: (load() ?: seed().also { save(it) }).also { data = it }

    private fun load(): ByteArray? = runCatching {
        MainActivityRuntime.prefs.getString(KEY, null)?.let { Base64.decode(it, Base64.NO_WRAP) }?.takeIf { it.size == SLOTS * SIZE }
    }.getOrNull()

    private fun save(d: ByteArray) {
        data = d
        runCatching { MainActivityRuntime.prefs.edit { putString(KEY, Base64.encodeToString(d, Base64.NO_WRAP)) } }
        revision++
    }

    /** The first history: the memory cards' (slot 1, then 2), else the games played in the app. */
    private fun seed(): ByteArray = fromCards() ?: fromPlayTime()

    /**
     * The history on the card in slot 1, else slot 2, as the console reads it at its start. A card
     * can hold more than one region's system folder; the fullest is taken.
     */
    private fun fromCards(): ByteArray? = runCatching {
        val ctx = MainActivityRuntime.instance ?: return null
        val s = com.armsx2.config.ConfigStore.loadGlobal().system
        val dir = com.armsx2.MemoryCardBackup.cardsDir(ctx)
        listOf(s.memoryCardSlot1Enabled to s.memoryCardSlot1Filename, s.memoryCardSlot2Enabled to s.memoryCardSlot2Filename)
            .filter { it.first && it.second.isNotBlank() }
            .firstNotNullOfOrNull { (_, file) ->
                com.armsx2.memcard.Ps2MemoryCard.open(File(dir, file))?.use { card ->
                    card.saves().filter { SYSTEM_FOLDER.matches(it.folder) }
                        .mapNotNull { it.read("history")?.takeIf { b -> b.size >= SLOTS * SIZE }?.copyOf(SLOTS * SIZE) }
                        .maxByOrNull { b -> (0 until SLOTS).count { b[it * SIZE].toInt() != 0 } }
                        ?.takeIf { b -> (0 until SLOTS).any { b[it * SIZE].toInt() != 0 } }
                }
            }
    }.getOrNull()

    /**
     * The games played in the app, as the console would have counted them: an hour of play for
     * each start (at least one, 63 at most), the 21 played longest, each dated the day it was last played.
     */
    private fun fromPlayTime(): ByteArray {
        val d = ByteArray(SLOTS * SIZE)
        val played = com.armsx2.PlayTime.allPlayed()
            .mapNotNull { (serial, secs, last) -> bootName(serial)?.let { Triple(it, secs, last) } }
            .filter { it.second > 0L }
            .sortedByDescending { it.second }
            .take(SLOTS)
        // Oldest first, so that the places fill as they would have.
        for ((name, secs, last) in played.sortedBy { it.third }) {
            val date = stamp(if (last > 0L) last else System.currentTimeMillis())
            repeat((1 + secs / 3600L).toInt().coerceIn(1, 63)) { add(d, name, date) }
        }
        return d
    }
}
