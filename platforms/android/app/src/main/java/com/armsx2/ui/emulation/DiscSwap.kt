package com.armsx2.ui.emulation

import android.net.Uri
import androidx.compose.runtime.mutableStateOf
import com.armsx2.GameInfo
import com.armsx2.data.library.GameLibraryRepository
import com.armsx2.data.library.M3uPlaylist
import com.armsx2.runtime.MainActivityRuntime
import kr.co.iefriends.pcsx2.NativeApp
import java.util.Locale

/**
 * Swap Disc for a game on more than one disc: the game's other discs from the library, rather than
 * a file browser on whatever folder it showed last. A library entry is another disc of the game in
 * the drive when its file name is the same once the disc number is taken out ("Game (Disc 1).chd"
 * and "Game (Disc 2).chd") and its extension matches. Anything less certain gets the file browser,
 * which the chooser also offers. A game booted from a playlist (.m3u) offers the playlist's discs,
 * in its order.
 */
internal object DiscSwap {
    /** The discs on offer, while the chooser is up. */
    val choices = mutableStateOf<List<GameInfo>?>(null)

    // The image put in the drive by a swap, with the game it was swapped into.
    private var mounted: Pair<Uri, String>? = null

    /** A disc as a swap sees it: [title] is the database's name for [serial], [playlist] the discs
     *  of the playlist it was booted from. */
    internal data class Disc(
        val uri: String,
        val serial: String?,
        val fileName: String?,
        val title: String?,
        val playlist: List<String> = emptyList(),
    )

    // The disc a swap put in the drive, while it is another game's and its program has not started.
    @Volatile private var waiting: Disc? = null

    /** True while the drive holds another game's disc and the game before it still runs. */
    val otherGameInDrive: Boolean get() = waiting != null

    private val marker = Regex("""(?i)\b(?:disc|disk|cd)\s*[._-]?\s*(\d{1,2})\b""")

    /** The disc number in a file name, if it has one. */
    fun number(fileName: String): Int? =
        marker.find(fileName.substringBeforeLast('.'))?.groupValues?.get(1)?.toIntOrNull()

    private fun family(fileName: String): String? {
        val stem = fileName.substringBeforeLast('.')
        if (!marker.containsMatchIn(stem)) return null
        return words(marker.replace(stem, " "))
    }

    private fun words(text: String): String =
        text.lowercase(Locale.ROOT).replace(Regex("[^\\p{L}\\p{N}]+"), " ").trim()

    /** True when [a] and [b] are discs of one set: both carry a disc number, and they match once it
     *  is taken out, extension included. */
    fun sameDiscSet(a: String, b: String): Boolean {
        val key = family(a) ?: return false
        return a.substringAfterLast('.', "").equals(b.substringAfterLast('.', ""), ignoreCase = true) && family(b) == key
    }

    // What the database's titles of one game's discs differ in: all from the disc on ("[Disc 2 of 3]",
    // "[ディスク2/2]", "[Lucia Disc]"), and any other part in brackets ("Cy Girls [Ice] [Disc 1 of 2]").
    private val titleTag = Regex("""(?i)[\[(][^\[(]*(?:dis[ck]\b|ディスク).*$|[\[(][^\])]*[\])]""")

    /** The words of a database title that name the game; empty for a title the database lacks. */
    private fun gameName(title: String?): String = words(title.orEmpty().replace(titleTag, " "))

    /**
     * True when [swapped]'s own program, once it starts, is another game than [running]. The discs of
     * one game have serials of their own, so a new serial alone says nothing. One playlist, file names
     * that differ in the disc number, or one title in the database make them one game; so does a disc
     * the database does not know, because a player in the middle of a game must not lose its settings
     * and memory cards to a guess. A running disc the database does not know may be a cheat disc, which
     * is another game than the one it starts.
     */
    internal fun isAnotherGame(running: Disc, swapped: Disc): Boolean {
        if (swapped.serial.isNullOrBlank() || swapped.serial == running.serial || swapped.uri in running.playlist) return false
        if (sameDiscSet(running.fileName.orEmpty(), swapped.fileName.orEmpty())) return false
        val name = gameName(swapped.title)
        return name.isNotEmpty() && name != gameName(running.title)
    }

    /** [swapped] is in the drive of [running], which goes on: a swap does not reset the console. */
    internal fun put(running: Disc, swapped: Disc) {
        waiting = swapped.takeIf { isAnotherGame(running, it) }
    }

    /** The disc of [serial] has started its own program: that disc if it makes another game the one
     *  running, null if the game running stays what it was. */
    internal fun started(serial: String): Disc? =
        waiting?.takeIf { it.serial == serial }?.also { waiting = null }

    /** The discs of [current]'s game in [library], [current] among them, in disc order; empty when
     *  there is only the one. */
    fun siblings(current: GameInfo, library: List<GameInfo>): List<GameInfo> {
        val name = current.fileName ?: return emptyList()
        return library
            .filter { game -> game.fileName?.let { sameDiscSet(name, it) } == true }
            .distinctBy { it.uri }
            .sortedBy { number(it.fileName.orEmpty()) ?: Int.MAX_VALUE }
            .takeIf { it.size > 1 }
            .orEmpty()
    }

    /** The menu's Swap Disc: the chooser when the library holds this game's other discs, the file
     *  browser otherwise. */
    fun open() {
        val game = MainActivityRuntime.currentGame.value
        val context = MainActivityRuntime.instance?.applicationContext
        if (game == null || context == null) {
            MainActivityRuntime.promptSwapDisc()
            return
        }
        if (game.discs.size > 1) {
            choices.value = playlistDiscs(game)
            return
        }
        kotlin.concurrent.thread(name = "swap-disc-list") {
            val library = runCatching { GameLibraryRepository(context).loadCached().games }.getOrDefault(emptyList())
            val discs = siblings(game, library)
            MainActivityRuntime.instance?.runOnUiThread {
                if (discs.isEmpty()) MainActivityRuntime.promptSwapDisc() else choices.value = discs
            }
        }
    }

    /** A playlist's discs as the chooser's entries, under the set's serial for their cover. */
    private fun playlistDiscs(game: GameInfo): List<GameInfo> = game.discs.map { disc ->
        val name = disc.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':').orEmpty()
        GameInfo(
            uri = disc,
            title = name.substringBeforeLast('.').ifBlank { game.title },
            serial = game.serial,
            extension = name.substringAfterLast('.', "").uppercase(),
            platform = game.platform,
        )
    }

    /** The chooser's name for [disc]: "Disc N" by its place in the playlist the game was booted
     *  from, or by the number in its file name; its title otherwise. */
    fun label(disc: GameInfo): String {
        val n = MainActivityRuntime.currentGame.value?.discs?.indexOf(disc.uri)?.takeIf { it >= 0 }?.plus(1)
            ?: disc.fileName?.let(::number)
        return n?.let { com.armsx2.i18n.I18n.get("swapDisc.discNumber").format(it) } ?: disc.title
    }

    fun choose(game: GameInfo) {
        choices.value = null
        // By path for a file, as a boot is: the core opens a path or a document, not a file:// URL.
        if (!inDrive(game)) MainActivityRuntime.swapDiscTo(com.armsx2.data.library.M3uPlaylist.launchPath(game.uri))
    }

    fun browse() {
        choices.value = null
        MainActivityRuntime.promptSwapDisc()
    }

    fun close() {
        choices.value = null
    }

    /** Called once a swap has gone through, before the VM resumes. [runningSerial] is the core's
     *  serial from before the swap, for a boot the app has no entry for. */
    fun noteMounted(uri: String, runningSerial: String?) {
        val running = MainActivityRuntime.currentGame.value
        running?.let { mounted = it.uri to uri }
        put(
            disc(running?.uri?.toString().orEmpty(), running?.serial ?: runningSerial, running?.discs.orEmpty()),
            disc(uri, NativeApp.getGameSerial()),
        )
    }

    /** Called at every boot: whatever an earlier session swapped in is out of the drive. */
    fun forget() {
        mounted = null
        waiting = null
    }

    private fun disc(uri: String, serial: String?, playlist: List<Uri> = emptyList()) = Disc(
        uri, serial,
        fileName = Uri.parse(uri).lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':'),
        title = serial?.let(NativeApp::getTitlesForSerial)?.substringBefore('\n'),
        playlist = playlist.map(M3uPlaylist::launchPath),
    )

    fun inDrive(game: GameInfo): Boolean {
        val booted = MainActivityRuntime.currentGame.value ?: return false
        // A playlist boots its first disc.
        val swapped = mounted?.takeIf { it.first == booted.uri }?.second
            ?: return game.uri == (booted.discs.firstOrNull() ?: booted.uri)
        return swapped == com.armsx2.data.library.M3uPlaylist.launchPath(game.uri) || swapped == game.uri.toString()
    }
}
