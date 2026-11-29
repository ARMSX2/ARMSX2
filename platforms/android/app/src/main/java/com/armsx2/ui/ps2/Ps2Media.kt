package com.armsx2.ui.ps2

import android.content.Context
import android.media.AudioAttributes
import android.media.MediaMetadataRetriever
import android.media.MediaPlayer
import android.net.Uri
import android.provider.DocumentsContract
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.core.content.edit
import androidx.documentfile.provider.DocumentFile
import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONArray
import java.io.File

/**
 * What PS2 Mode's CD Player and DVD player play, and where it comes from: the music and videos
 * folders in ARMSX2's data folder (what Import copies in) and the folders added with Add Folder,
 * played where they are. A file is known everywhere by one string: its path, or its content Uri in
 * an added folder.
 *
 * The music is gathered into CDs, one per folder that holds songs, named after the folder (as a
 * ripped album comes); a CD's tracks are in their track numbers' order, else their names'.
 */
internal object Ps2Media {
    enum class Kind(val dir: String, val key: String) { MUSIC("music", "ps2.media.music"), VIDEO("videos", "ps2.media.video") }

    /** The formats this build plays: those Android's own player reads on every phone. */
    val AUDIO = linkedSetOf("mp3", "m4a", "m4b", "aac", "flac", "ogg", "oga", "opus", "wav", "3gp", "amr", "awb", "mka", "weba", "mid", "midi", "xmf", "mxmf", "rtttl", "rtx", "ota", "imy")
    val VIDEO = linkedSetOf("mp4", "m4v", "mov", "mkv", "webm", "3gp", "3g2", "ts", "m2ts", "mts", "mpg", "mpeg")

    fun extension(name: String) = name.substringAfterLast('.', "").lowercase()
    fun plays(kind: Kind, name: String) = extension(name) in (if (kind == Kind.MUSIC) AUDIO else VIDEO)

    /** The formats as a menu lists them: "MP3, M4A, FLAC ...". */
    fun formatList(kind: Kind): String = (if (kind == Kind.MUSIC) AUDIO else VIDEO).joinToString(", ") { it.uppercase() }

    /** Bumped when the folders or what is in them change, so the lists read them again. */
    val changes = mutableIntStateOf(0)

    fun dir(context: Context, kind: Kind): File = File(MainActivityRuntime.assetCopyRoot(context), kind.dir).apply { mkdirs() }

    /** The folders added with Add Folder: paths, or tree Uris. */
    fun folders(kind: Kind): List<String> = runCatching {
        val a = JSONArray(MainActivityRuntime.prefs.getString(kind.key, "[]"))
        (0 until a.length()).map { a.getString(it) }
    }.getOrDefault(emptyList())

    private fun setFolders(kind: Kind, list: List<String>) {
        MainActivityRuntime.prefs.edit { putString(kind.key, JSONArray(list.distinct()).toString()) }
        changes.intValue++
    }

    fun addFolder(kind: Kind, doc: DocumentFile) {
        val id = if (doc.uri.scheme == "file") doc.uri.path ?: return else doc.uri.toString()
        setFolders(kind, folders(kind) + id)
    }

    fun removeFolder(kind: Kind, id: String) = setFolders(kind, folders(kind) - id)

    /** A folder's name as a list shows it. */
    fun folderName(context: Context, id: String): String =
        if (id.startsWith("content:")) DocumentFile.fromTreeUri(context, Uri.parse(id))?.name ?: id else File(id).name

    /** A file found: [id] its path or content Uri, [name] its file name, [folder] the folder it is in. */
    class Item(val id: String, val name: String, val folder: String, val folderKey: String)

    /** A CD: the songs of one folder. */
    class Album(val key: String, val title: String, val tracks: List<Item>)

    /** Every file of [kind] in its folder and the added ones. Blocking: IO thread. */
    fun scan(context: Context, kind: Kind): List<Item> {
        val out = ArrayList<Item>()
        walkFile(dir(context, kind), kind, out, 0)
        for (f in folders(kind)) {
            if (f.startsWith("content:")) {
                val tree = Uri.parse(f)
                runCatching { walkTree(context, tree, DocumentsContract.getTreeDocumentId(tree), folderName(context, f), kind, out, 0) }
            } else walkFile(File(f), kind, out, 0)
        }
        return out.distinctBy { it.id }
    }

    private fun walkFile(dir: File, kind: Kind, out: MutableList<Item>, depth: Int) {
        if (depth > 6) return
        val list = dir.listFiles() ?: return
        for (f in list.sortedBy { it.name.lowercase() }) {
            if (f.name.startsWith('.')) continue
            if (f.isDirectory) walkFile(f, kind, out, depth + 1)
            else if (plays(kind, f.name)) out += Item(f.absolutePath, f.name, dir.name, dir.absolutePath)
        }
    }

    private fun walkTree(context: Context, tree: Uri, docId: String, name: String, kind: Kind, out: MutableList<Item>, depth: Int) {
        if (depth > 6) return
        val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId)
        val dirs = ArrayList<Pair<String, String>>()
        context.contentResolver.query(
            children,
            arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE),
            null, null, null,
        )?.use { c ->
            while (c.moveToNext()) {
                val id = c.getString(0) ?: continue
                val n = c.getString(1) ?: continue
                if (n.startsWith('.')) continue
                if (c.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR) dirs += id to n
                else if (plays(kind, n)) out += Item(DocumentsContract.buildDocumentUriUsingTree(tree, id).toString(), n, name, "$tree#$docId")
            }
        }
        for ((id, n) in dirs.sortedBy { it.second.lowercase() }) walkTree(context, tree, id, n, kind, out, depth + 1)
    }

    /** The music as CDs, one per folder, in their names' order (the tracks still unordered: [tracks] orders them). */
    fun albums(context: Context): List<Album> =
        scan(context, Kind.MUSIC).groupBy { it.folderKey }.map { (key, items) -> Album(key, items.first().folder, items) }
            .sortedBy { it.title.lowercase() }

    /** A CD's tracks in their track numbers' order (read from the songs' tags), else their names'. Blocking: IO thread. */
    fun tracks(context: Context, album: Album): List<Item> {
        val numbered = album.tracks.map { it to trackNumber(context, it) }
        return numbered.sortedWith(compareBy({ if (it.second > 0) it.second else Int.MAX_VALUE }, { it.first.name.lowercase() })).map { it.first }
    }

    private fun trackNumber(context: Context, item: Item): Int = runCatching {
        MediaMetadataRetriever().use { m ->
            if (item.id.startsWith("content:")) m.setDataSource(context, Uri.parse(item.id)) else m.setDataSource(item.id)
            m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_CD_TRACK_NUMBER)?.substringBefore('/')?.trim()?.toIntOrNull() ?: 0
        }
    }.getOrDefault(0)

    /** Copies [uri] into the [kind] folder; false when it could not be read or is not a kind it plays. */
    fun import(context: Context, kind: Kind, uri: Uri): Boolean = runCatching {
        val name = DocumentFile.fromSingleUri(context, uri)?.name ?: uri.lastPathSegment?.substringAfterLast('/') ?: return false
        if (!plays(kind, name)) return false
        val out = File(dir(context, kind), name)
        context.contentResolver.openInputStream(uri)?.use { input -> out.outputStream().use { input.copyTo(it) } } ?: return false
        changes.intValue++
        true
    }.getOrDefault(false)
}

/**
 * The CD Player's sound: an album played a track at a time through Android's own player, as the
 * console's CD player plays a disc: on through its tracks, in order, shuffled, or the order picked
 * in Program mode, each once or over again. The menu's music holds while a CD plays.
 */
internal object Ps2CdAudio {
    enum class State { STOPPED, PLAYING, PAUSED }
    enum class Repeat { OFF, ONE, ALL }

    val state = mutableStateOf(State.STOPPED)
    /** The album playing (or last played), its tracks in order, and which of them is in the player. */
    val album = mutableStateOf<Ps2Media.Album?>(null)
    val tracks = mutableStateOf<List<Ps2Media.Item>>(emptyList())
    val track = mutableIntStateOf(0)
    val repeat = mutableStateOf(Repeat.OFF)
    val shuffle = mutableStateOf(false)
    /** Program mode's order (track indices), and whether it is on. */
    val program = mutableStateOf<List<Int>>(emptyList())
    val programOn = mutableStateOf(false)
    /** Repeat A-B: where A and B are in the track (milliseconds), -1 when not set. */
    val abStart = mutableLongStateOf(-1L)
    val abEnd = mutableLongStateOf(-1L)
    /** Where the track is, in milliseconds, as the player last said. */
    val position = mutableLongStateOf(0L)

    private var player: MediaPlayer? = null
    private var appContext: Context? = null
    private var order: List<Int> = emptyList()

    /** Plays track [index] of [album] (its tracks [list], in order). */
    fun play(context: Context, album: Ps2Media.Album, list: List<Ps2Media.Item>, index: Int) {
        appContext = context.applicationContext
        this.album.value = album
        tracks.value = list
        order = makeOrder(list.size, index)
        start(index)
    }

    private fun makeOrder(n: Int, first: Int): List<Int> = when {
        programOn.value && program.value.any { it in 0 until n } -> program.value.filter { it in 0 until n }.let { if (first in it) it else listOf(first) + it }
        shuffle.value -> listOf(first) + (0 until n).filter { it != first }.shuffled()
        else -> (0 until n).toList()
    }

    private fun start(index: Int) {
        val ctx = appContext ?: return
        val item = tracks.value.getOrNull(index) ?: return
        release()
        track.intValue = index
        position.longValue = 0L
        abStart.longValue = -1L
        abEnd.longValue = -1L
        val mp = MediaPlayer()
        runCatching {
            mp.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            if (item.id.startsWith("content:")) mp.setDataSource(ctx, Uri.parse(item.id)) else mp.setDataSource(item.id)
            mp.setOnCompletionListener { onFinished() }
            mp.setOnErrorListener { _, _, _ -> onFinished(); true }
            mp.prepare()
            mp.start()
        }.onFailure { mp.release(); state.value = State.STOPPED; return }
        player = mp
        state.value = State.PLAYING
        Ps2Music.hold()
    }

    private fun onFinished() {
        val n = tracks.value.size
        if (n == 0) { stop(); return }
        if (repeat.value == Repeat.ONE) { start(track.intValue); return }
        val at = order.indexOf(track.intValue)
        val next = order.getOrNull(at + 1)
        when {
            next != null -> start(next)
            repeat.value == Repeat.ALL -> start(order.firstOrNull() ?: 0)
            else -> stop()
        }
    }

    fun pause() {
        val p = player ?: return
        if (state.value == State.PLAYING) { runCatching { p.pause() }; state.value = State.PAUSED }
    }

    fun resume() {
        val p = player
        if (p == null) { start(track.intValue); return }
        if (state.value == State.PAUSED) { runCatching { p.start() }; state.value = State.PLAYING; Ps2Music.hold() }
    }

    fun stop() {
        release()
        state.value = State.STOPPED
        position.longValue = 0L
    }

    /** The next track in the order playing; at the last, the first. */
    fun next() {
        val n = tracks.value.size
        if (n == 0) return
        if (order.isEmpty()) order = makeOrder(n, track.intValue)
        val at = order.indexOf(track.intValue)
        val to = order.getOrNull(at + 1) ?: order.first()
        if (state.value == State.STOPPED) { track.intValue = to; return }
        start(to)
    }

    /** Back to the start of the track; within its first two seconds, the track before it. */
    fun previous() {
        val n = tracks.value.size
        if (n == 0) return
        if (order.isEmpty()) order = makeOrder(n, track.intValue)
        val p = player
        if (p != null && state.value != State.STOPPED && (runCatching { p.currentPosition }.getOrDefault(0) > 2000)) {
            runCatching { p.seekTo(0) }
            position.longValue = 0L
            return
        }
        val at = order.indexOf(track.intValue)
        val to = order.getOrNull(at - 1) ?: order.last()
        if (state.value == State.STOPPED) { track.intValue = to; return }
        start(to)
    }

    /** Fast forward or back by [ms]. */
    fun seekBy(ms: Int) {
        val p = player ?: return
        runCatching {
            val to = (p.currentPosition + ms).coerceIn(0, (p.duration - 500).coerceAtLeast(0))
            p.seekTo(to)
            position.longValue = to.toLong()
        }
    }

    /** Reads where the track is (the player view asks every frame); past B, back to A. */
    fun poll(): Long {
        val p = player ?: return position.longValue
        if (state.value == State.PLAYING) runCatching {
            val at = p.currentPosition.toLong()
            val a = abStart.longValue; val b = abEnd.longValue
            if (a >= 0L && b > a && at >= b) { p.seekTo(a.toInt()); position.longValue = a } else position.longValue = at
        }
        return position.longValue
    }

    /** Repeat A-B: A where the track is, then B, then off again. */
    fun markAb() {
        val at = poll()
        when {
            abStart.longValue < 0L -> abStart.longValue = at
            abEnd.longValue < 0L -> if (at > abStart.longValue + 500L) abEnd.longValue = at else abStart.longValue = -1L
            else -> { abStart.longValue = -1L; abEnd.longValue = -1L }
        }
    }

    /** The order changed (Shuffle, Program): the next tracks follow it. */
    fun reorder() {
        order = makeOrder(tracks.value.size, track.intValue)
    }

    private fun release() {
        player?.let { runCatching { it.stop() }; it.release() }
        player = null
    }

    /** Paused because the app went to the background: it plays on when the app is back. */
    @Volatile private var pausedForBackground = false

    /** The app went to the background or came back: a CD playing pauses, and goes on after. */
    fun setForeground(fg: Boolean) {
        if (!fg) {
            if (state.value == State.PLAYING) { pause(); pausedForBackground = true }
        } else if (pausedForBackground) {
            pausedForBackground = false
            if (state.value == State.PAUSED) resume()
        }
    }

    /** PS2 Mode is leaving: the CD stops. */
    fun shutdown() {
        stop()
        album.value = null
        tracks.value = emptyList()
        order = emptyList()
        abStart.longValue = -1L
        abEnd.longValue = -1L
    }
}
