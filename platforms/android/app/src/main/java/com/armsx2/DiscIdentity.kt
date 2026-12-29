package com.armsx2

import kr.co.iefriends.pcsx2.NativeApp

/**
 * Serial + CRC for a disc image, resolved WITHOUT booting it.
 *
 * The CRC used to appear only once a game had been launched, because every consumer read
 * `VMManager::GetCurrentCRC()`, which is set from the booted ELF and zeroed on shutdown. That left
 * the Info tab blank outside a game and made patch installs refuse outright, since the core only
 * loads `<SERIAL>_<CRC>.pnach` — you had to boot a game just to be allowed to install a patch for it.
 *
 * The capability already existed: `NativeApp.getGameTitle(path)` calls `GameList::PopulateEntryFromPath`,
 * which opens the image and computes serial and CRC with no VM at all. It had zero callers. This is
 * the wrapper it needed.
 *
 * **Blocking — never call from the main thread.** It reads the image's boot ELF (roughly 1–10 MB,
 * more for a compressed .chd, which decompresses on the way). Results are memoised per path for the
 * process lifetime; a disc image's identity cannot change without the file changing.
 *
 * While a game is booting or running this answers null for any disc image the VM does not report:
 * the probe goes through the core's one CDVD, which the game holds (see GameList::IdentifyPath). A
 * null is not memoised, so the same call works again once the game has closed.
 */
object DiscIdentity {
    data class Id(val serial: String?, val crc: String?)

    private val cache = HashMap<String, Id>()

    /** Cached lookup, or null if the image could not be identified. */
    fun of(path: String): Id? {
        if (path.isBlank()) return null
        synchronized(cache) { cache[path]?.let { return it } }
        val id = probe(path) ?: return null
        synchronized(cache) { cache[path] = id }
        return id
    }

    /** Just the CRC as 8 uppercase hex digits, or null. */
    fun crcOf(path: String): String? = of(path)?.crc

    /** Same, from a [GameInfo]'s uri. Derives the native path exactly as the launcher does
     *  (MainActivityRuntime's launchPath), so identity and boot always agree on the same file. */
    fun of(uri: android.net.Uri): Id? = of(nativePath(uri))

    fun crcOf(uri: android.net.Uri): String? = of(uri)?.crc

    /** Eight hex digits, as CRCs are rendered and as PNACH filenames spell them. */
    val CRC_PATTERN = Regex("[0-9A-Fa-f]{8}")

    /**
     * The CRC for [game], preferring the running VM and falling back to identifying the image.
     *
     * One copy, called from the Info tab and from the library's long-press sheet. It was already
     * duplicated once; a third copy was going to drift.
     *
     * Reads the VM only when the serial it reports matches this game — otherwise a different
     * running game would lend its CRC to whatever the user long-pressed.
     */
    suspend fun resolve(uri: android.net.Uri, serial: String?): String? =
        kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
            runCatching {
                val wanted = serial?.takeIf { it.isNotBlank() }
                if (wanted != null &&
                    kr.co.iefriends.pcsx2.NativeApp.getGameSerial()?.takeIf { it.isNotBlank() } == wanted
                ) {
                    kr.co.iefriends.pcsx2.NativeApp.getGameCRC()
                        ?.takeIf { it.matches(CRC_PATTERN) && it != "00000000" }
                        ?.uppercase()
                } else {
                    null
                }
            }.getOrNull() ?: crcOf(uri)?.uppercase()
        }

    /** Internal-use path the native side expects for [uri]. Also used by [com.armsx2.RaLibrary]
     *  to hash a disc for RetroAchievements identification. */
    fun nativePath(uri: android.net.Uri): String =
        if (uri.scheme == "file") uri.path ?: uri.toString() else uri.toString()

    private fun probe(path: String): Id? {
        // "title|serial|serial (CRC)" — the third field is the only place the CRC is exposed.
        val raw = runCatching { NativeApp.getGameTitle(path) }.getOrNull()
            ?.takeIf { it.isNotBlank() } ?: return null
        val parts = raw.split('|')
        if (parts.size < 3) return null
        val serial = parts[1].trim().takeIf { it.isNotBlank() }
        // Pull the CRC back out of "SLUS-20870 (FDD12792)". The formatter uses %08X unconditionally,
        // so an unidentified image yields the literal 00000000 sentinel rather than an empty field —
        // reject it, or callers will happily build a <serial>_00000000.pnach that can never load.
        val crc = Regex("\\(([0-9A-Fa-f]{8})\\)").find(parts[2])?.groupValues?.get(1)
            ?.uppercase()?.takeIf { it != "00000000" }
        if (serial == null && crc == null) return null
        return Id(serial, crc)
    }
}
