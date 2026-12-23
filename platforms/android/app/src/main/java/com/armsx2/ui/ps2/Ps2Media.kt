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
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import java.io.File
import java.io.InputStream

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

    /** Songs and films in containers Android cannot read at all: FFmpeg's ([Ps2FFmpeg]), where this build has it. */
    private val FFMPEG_AUDIO = listOf("aif", "aiff", "aifc", "wma")
    private val FFMPEG_VIDEO = listOf("avi", "divx", "xvid", "vob", "wmv", "asf")

    /**
     * The formats this build plays: those Android's own player reads on every phone, and with FFmpeg
     * the rest. A file Android reads but cannot decode (ALAC in an M4A, a film's DTS sound) goes to
     * FFmpeg too, as the players find it.
     */
    val AUDIO: Set<String> = linkedSetOf("mp3", "m4a", "m4b", "aac", "flac", "ogg", "oga", "opus", "wav", "3gp", "amr", "awb", "mka", "weba", "mid", "midi", "xmf", "mxmf", "rtttl", "rtx", "ota", "imy")
        .apply { if (Ps2FFmpeg.available) addAll(FFMPEG_AUDIO) }
    val VIDEO: Set<String> = linkedSetOf("mp4", "m4v", "mov", "mkv", "webm", "3gp", "3g2", "ts", "m2ts", "mts", "mpg", "mpeg")
        .apply { if (Ps2FFmpeg.available) addAll(FFMPEG_VIDEO) }

    fun extension(name: String) = name.substringAfterLast('.', "").lowercase()
    fun plays(kind: Kind, name: String) = extension(name) in (if (kind == Kind.MUSIC) AUDIO else VIDEO)

    /** A file only FFmpeg reads: straight to it, without asking Android's player first. */
    fun ffmpegOnly(name: String) = Ps2FFmpeg.available && extension(name).let { it in FFMPEG_AUDIO || it in FFMPEG_VIDEO }

    /**
     * Whether Android's own player can play [item]: it reads the container and has a decoder for the
     * picture's format and the first sound's. An M4A of ALAC reads but does not decode; an MKV of a
     * film with DTS sound reads with the sound left out, which FFmpeg's count of sound streams shows.
     * Blocking: IO thread. (As ARMSX3's XMB Mode decides it, and the sound left out besides.)
     */
    fun androidPlays(context: Context, item: Item): Boolean {
        if (ffmpegOnly(item.name)) return false
        val extractor = android.media.MediaExtractor()
        return try {
            if (item.id.startsWith("content:")) extractor.setDataSource(context, Uri.parse(item.id), null) else extractor.setDataSource(item.id)
            val decoders = android.media.MediaCodecList(android.media.MediaCodecList.REGULAR_CODECS).codecInfos
                .filter { !it.isEncoder }.flatMap { it.supportedTypes.map(String::lowercase) }.toSet()
            var video = false
            var audio = false
            for (i in 0 until extractor.trackCount) {
                val mime = extractor.getTrackFormat(i).getString(android.media.MediaFormat.KEY_MIME)?.lowercase() ?: continue
                val isVideo = mime.startsWith("video/")
                val isAudio = mime.startsWith("audio/")
                if ((isVideo && !video) || (isAudio && !audio)) {
                    if (mime !in decoders) return false
                    if (isVideo) video = true else audio = true
                }
            }
            // Read without its sound (no decoder for it here, so the reader dropped it): FFmpeg plays it with.
            if (video && !audio && Ps2FFmpeg.available && (withPath(context, item.id) { Ps2FFmpeg.audioStreams(it) } ?: 0) > 0) return false
            video || audio
        } catch (_: Exception) {
            false
        } finally {
            runCatching { extractor.release() }
        }
    }

    /**
     * [block] with a path FFmpeg can open for [id]: the file's own, or for a file in an added folder
     * the descriptor its provider opens, as /proc/self/fd/N (FFmpeg reads a copy of it, so it may close
     * after). Null when it cannot be opened. Blocking: IO thread.
     */
    fun <T> withPath(context: Context, id: String, block: (String) -> T): T? {
        if (!id.startsWith("content:")) return block(id)
        val pfd = runCatching { context.contentResolver.openFileDescriptor(Uri.parse(id), "r") }.getOrNull() ?: return null
        return try { block("/proc/self/fd/${pfd.fd}") } finally { runCatching { pfd.close() } }
    }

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

    /**
     * A file found: [id] its path or content Uri, [name] its file name, [folder] the folder it is in;
     * [owned] when it is in ARMSX2's own folder (what Import copied in), which Delete may remove: an
     * added folder's files are the user's own. [title] a song's own title from its tags, once its
     * CD's tracks have been read.
     */
    class Item(val id: String, val name: String, val folder: String, val folderKey: String, val owned: Boolean = false) {
        @Volatile var title: String? = null
    }

    /** A CD: the songs of one folder; [cover] its picture (a file, a document, or "embedded:" a song's own), if it has one. */
    class Album(val key: String, val title: String, val tracks: List<Item>, val cover: String? = null) {
        /** Its songs are Import's copies, which Delete may remove. */
        val owned: Boolean get() = tracks.isNotEmpty() && tracks.all { it.owned }
    }

    /** A song's name as the CD Player shows it: its own title, else its file name without a leading track number. The
     *  number stays when nothing follows it but the "(2)" of a second file of that name ([addFile]). */
    fun songTitle(item: Item): String = item.title?.takeIf { it.isNotBlank() } ?: item.name.substringBeforeLast('.').let { n ->
        val rest = n.replace(Regex("^\\d{1,3}\\s*[-._)]?\\s+"), "")
        if (rest.isBlank() || rest.matches(Regex("\\(\\d+\\)"))) n else rest
    }

    /** Album Covers: a CD's picture on it in the list and on the player's cube; on until switched off. */
    fun coversOn(): Boolean = runCatching { MainActivityRuntime.prefs.getBoolean(COVERS_KEY, true) }.getOrDefault(true)

    fun setCoversOn(on: Boolean) {
        MainActivityRuntime.prefs.edit { putBoolean(COVERS_KEY, on) }
        changes.intValue++
    }

    private const val COVERS_KEY = "ps2.cd.covers"
    private val PICTURES = setOf("jpg", "jpeg", "png", "webp", "bmp")
    /** A cover's usual names, first found first; then Windows Media Player's AlbumArt_{GUID}, then the biggest picture. (As ARMSX3's XMB Mode picks.) */
    private val COVER_NAMES = listOf("cover", "folder", "front", "album", "albumart", "albumartsmall")

    /** Covers given with Change Cover, kept with the app (not the cache): <the album key's hash>-<time>.jpg. */
    private fun chosenDir(context: Context) = File(context.filesDir, "ps2-cd-covers").apply { mkdirs() }

    private fun hash(s: String) = java.security.MessageDigest.getInstance("SHA-1").digest(s.toByteArray()).joinToString("") { "%02x".format(it) }.take(24)

    /** The cover given to [albumKey] with Change Cover, if one was. */
    fun chosenCover(context: Context, albumKey: String): File? {
        val id = hash(albumKey)
        return chosenDir(context).listFiles().orEmpty().filter { it.name.startsWith("$id-") && it.length() > 0 }.maxByOrNull { it.lastModified() }
    }

    /**
     * Change Cover: [read]'s picture the cover of [albumKey], kept no larger than 1024 px; a file of its
     * own each time, so nothing goes on showing the one before. Blocking: IO thread.
     */
    fun setCover(context: Context, albumKey: String, read: () -> ByteArray?): Boolean {
        val bytes = runCatching { read() }.getOrNull() ?: return false
        val bounds = android.graphics.BitmapFactory.Options().apply { inJustDecodeBounds = true }
        android.graphics.BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        var sample = 1
        while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) >= 1024) sample *= 2
        val bmp = android.graphics.BitmapFactory.decodeByteArray(bytes, 0, bytes.size, android.graphics.BitmapFactory.Options().apply { inSampleSize = sample })
            ?: return false
        val id = hash(albumKey)
        val dir = chosenDir(context)
        val out = File(dir, "$id-${System.currentTimeMillis()}.jpg")
        val tmp = File(out.path + ".tmp")
        val saved = runCatching { tmp.outputStream().use { bmp.compress(android.graphics.Bitmap.CompressFormat.JPEG, 90, it) } && tmp.renameTo(out) }.getOrDefault(false)
        bmp.recycle()
        if (!saved) { tmp.delete(); return false }
        dir.listFiles().orEmpty().filter { it.name.startsWith("$id-") && it != out }.forEach { it.delete() }
        changes.intValue++
        return true
    }

    /** Original Cover: back to the one the album comes with. */
    fun clearCover(context: Context, albumKey: String) {
        val id = hash(albumKey)
        chosenDir(context).listFiles().orEmpty().filter { it.name.startsWith("$id-") }.forEach { it.delete() }
        changes.intValue++
    }
    /** Whether a song holds a picture of its own, by its id, once looked at (that reads the song). */
    private val embedded = java.util.concurrent.ConcurrentHashMap<String, Boolean>()

    /**
     * [album]'s picture: one given with Change Cover; else one in its folder (by name, Album Art, else
     * the biggest; not the pictures loose in the music folder itself, which is no album); else its
     * first song's own. Blocking: IO thread.
     */
    private fun findCover(context: Context, folderKey: String, tracks: List<Item>): String? {
        chosenCover(context, folderKey)?.let { return it.absolutePath }
        val pictures: List<Pair<String, String>> = runCatching {
            if (folderKey.startsWith("content:")) {
                val tree = Uri.parse(folderKey.substringBeforeLast('#'))
                val docId = folderKey.substringAfterLast('#')
                val out = ArrayList<Pair<String, String>>()
                context.contentResolver.query(
                    DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId),
                    arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_SIZE),
                    null, null, null,
                )?.use { c ->
                    val sized = ArrayList<Pair<Long, Pair<String, String>>>()
                    while (c.moveToNext()) {
                        val n = c.getString(1) ?: continue
                        if (extension(n) in PICTURES && !n.startsWith('.')) sized += c.getLong(2) to (n to DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)).toString())
                    }
                    sized.sortedByDescending { it.first }.forEach { out += it.second }
                }
                out
            } else if (File(folderKey).absolutePath == dir(context, Kind.MUSIC).absolutePath) emptyList()
            else File(folderKey).listFiles()?.filter { it.isFile && !it.name.startsWith('.') && extension(it.name) in PICTURES && it.length() > 0 }
                ?.sortedByDescending { it.length() }?.map { it.name to it.absolutePath }.orEmpty()
        }.getOrDefault(emptyList())
        fun base(n: String) = n.substringBeforeLast('.').lowercase()
        for (name in COVER_NAMES) pictures.firstOrNull { base(it.first) == name }?.let { return it.second }
        pictures.firstOrNull { base(it.first).startsWith("albumart") }?.let { return it.second }
        // Any name will do: of a cover, a booklet page and a disc scan, the biggest is the likeliest front.
        pictures.firstOrNull()?.let { return it.second }
        // A song's own picture, as most players show it: the first one Android's reader can open.
        val first = tracks.firstOrNull { !ffmpegOnly(it.name) } ?: return null
        val has = embedded.getOrPut(first.id) {
            runCatching {
                withRetriever { m ->
                    if (first.id.startsWith("content:")) m.setDataSource(context, Uri.parse(first.id)) else m.setDataSource(first.id)
                    m.embeddedPicture != null
                }
            }.getOrDefault(false)
        }
        return if (has) "embedded:${first.id}" else null
    }

    /** A cover's picture, no bigger than [size] across. Blocking: IO thread. */
    fun coverBitmap(context: Context, cover: String, size: Int): android.graphics.Bitmap? = runCatching {
        val o = android.graphics.BitmapFactory.Options()
        fun decode(opts: android.graphics.BitmapFactory.Options): android.graphics.Bitmap? = when {
            cover.startsWith("embedded:") -> withRetriever { m ->
                val id = cover.removePrefix("embedded:")
                if (id.startsWith("content:")) m.setDataSource(context, Uri.parse(id)) else m.setDataSource(id)
                m.embeddedPicture?.let { android.graphics.BitmapFactory.decodeByteArray(it, 0, it.size, opts) }
            }
            cover.startsWith("content:") -> context.contentResolver.openInputStream(Uri.parse(cover))?.use { android.graphics.BitmapFactory.decodeStream(it, null, opts) }
            else -> android.graphics.BitmapFactory.decodeFile(cover, opts)
        }
        o.inJustDecodeBounds = true
        decode(o)
        var sample = 1
        while (o.outWidth / (sample * 2) >= size && o.outHeight / (sample * 2) >= size) sample *= 2
        val bmp = decode(android.graphics.BitmapFactory.Options().apply { inSampleSize = sample }) ?: return@runCatching null
        val scale = size.toFloat() / maxOf(bmp.width, bmp.height)
        if (scale >= 1f) bmp else android.graphics.Bitmap.createScaledBitmap(bmp, (bmp.width * scale).toInt().coerceAtLeast(1), (bmp.height * scale).toInt().coerceAtLeast(1), true)
    }.getOrNull()

    /** Every file of [kind] in its folder and the added ones. Blocking: IO thread. */
    fun scan(context: Context, kind: Kind): List<Item> {
        val out = ArrayList<Item>()
        // ARMSX2's own folder first: a file it holds is Import's copy, even inside an added folder.
        walkFile(dir(context, kind), kind, out, 0, owned = true)
        for (f in folders(kind)) {
            if (f.startsWith("content:")) {
                val tree = Uri.parse(f)
                runCatching { walkTree(context, tree, DocumentsContract.getTreeDocumentId(tree), folderName(context, f), kind, out, 0) }
            } else walkFile(File(f), kind, out, 0, owned = false)
        }
        return out.distinctBy { it.id }
    }

    private fun walkFile(dir: File, kind: Kind, out: MutableList<Item>, depth: Int, owned: Boolean) {
        if (depth > 6) return
        val list = dir.listFiles() ?: return
        for (f in list.sortedBy { it.name.lowercase() }) {
            if (f.name.startsWith('.')) continue
            if (f.isDirectory) walkFile(f, kind, out, depth + 1, owned)
            else if (plays(kind, f.name)) out += Item(f.absolutePath, f.name, dir.name, dir.absolutePath, owned)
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
        scan(context, Kind.MUSIC).groupBy { it.folderKey }.map { (key, items) -> Album(key, items.first().folder, items, findCover(context, key, items)) }
            .sortedBy { it.title.lowercase() }

    /**
     * A CD's tracks in their track numbers' order (read from the songs' tags), else their names', each
     * with its own title read too ([Item.title]). Blocking: IO thread.
     */
    fun tracks(context: Context, album: Album): List<Item> {
        val numbered = album.tracks.map { it to readTags(context, it) }
        return numbered.sortedWith(compareBy({ if (it.second > 0) it.second else Int.MAX_VALUE }, { it.first.name.lowercase() })).map { it.first }
    }

    /** [item]'s track number (0 for none), its title kept on it: Android's reader's tags, FFmpeg's for what only it reads. */
    private fun readTags(context: Context, item: Item): Int {
        if (ffmpegOnly(item.name)) {
            val t = withPath(context, item.id) { Ps2FFmpeg.tags(it) } ?: return 0
            item.title = t.first.ifBlank { null }
            return t.second
        }
        return runCatching {
            withRetriever { m ->
                if (item.id.startsWith("content:")) m.setDataSource(context, Uri.parse(item.id)) else m.setDataSource(item.id)
                item.title = m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE)?.trim()?.ifBlank { null }
                m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_CD_TRACK_NUMBER)?.substringBefore('/')?.trim()?.toIntOrNull() ?: 0
            }
        }.getOrDefault(0)
    }

    /** Copies [uri] into the [kind] folder; false when it could not be read or is not a kind it plays. */
    fun import(context: Context, kind: Kind, uri: Uri): Boolean = runCatching {
        val name = fileName(DocumentFile.fromSingleUri(context, uri)?.name, uri.lastPathSegment) ?: return false
        if (!plays(kind, name)) return false
        if (!addFile(dir(context, kind), name) { context.contentResolver.openInputStream(uri) }) return false
        changes.intValue++
        true
    }.getOrDefault(false)

    /** The name a picked file gets: the last part of the [given] one, else of its [path]. The app it comes from gives
     *  the name, and one with folders in it would put the copy outside ours. */
    internal fun fileName(given: String?, path: String?): String? = (given ?: path)?.substringAfterLast('/')

    /** The copy being made: hidden from the lists, and written over by the next import if the app ends before it is whole. */
    private const val PART = ".import"

    /**
     * Copies what [open] reads into [dir] as [name], or as "name (2)" and on where another file has the name
     * (an empty one is written over). What is already there under one of those names is not copied again: the
     * file picked may be that very file. False when it could not be read or written, with nothing left of it.
     * One at a time, as they share [PART].
     */
    @Synchronized
    internal fun addFile(dir: File, name: String, open: () -> InputStream?): Boolean {
        val target = Ps2Picker.namesIn(dir, name).first { it.length() == 0L || holds(it, open) }
        if (target.length() > 0L) return true
        val part = File(dir, PART)
        try {
            open()?.use { input -> part.outputStream().use { input.copyTo(it) } } ?: return false
            return part.renameTo(target)
        } finally {
            part.delete()
        }
    }

    /** Whether [file] holds exactly what [open] reads. */
    private fun holds(file: File, open: () -> InputStream?): Boolean = open()?.use { a ->
        file.inputStream().use { b ->
            val fromA = ByteArray(64 * 1024)
            val fromB = ByteArray(fromA.size)
            var same: Boolean
            do {
                val n = fill(a, fromA)
                // Past a short last read, both still hold the block before, which was the same.
                same = n == fill(b, fromB) && fromA.contentEquals(fromB)
            } while (same && n == fromA.size)
            same
        }
    } ?: false

    /** Reads [from] until [into] is full or [from] ends; the bytes read. */
    private fun fill(from: InputStream, into: ByteArray): Int {
        var n = 0
        while (n < into.size) {
            val got = from.read(into, n, into.size - n)
            if (got < 0) break
            n += got
        }
        return n
    }

    /**
     * Delete: [items] gone from the [kind] folder, and a folder in it they leave holding nothing but
     * pictures (an album's cover) with them. Only Import's copies: a file outside that folder (an
     * added folder's are the user's own) is left alone. False when one would not go. Blocking: IO thread.
     */
    fun delete(context: Context, kind: Kind, items: List<Item>): Boolean {
        val root = runCatching { dir(context, kind).canonicalFile }.getOrNull() ?: return false
        fun inside(f: File) = f.path.startsWith(root.path + File.separator)
        var all = true
        for (item in items) {
            val f = if (item.id.startsWith("content:")) null else runCatching { File(item.id).canonicalFile }.getOrNull()
            if (f == null || !inside(f)) { all = false; continue }
            if (!f.delete() && f.exists()) { all = false; continue }
            // Its album's folder once no song is left in it (the music folder itself stays).
            var parent = f.parentFile
            while (parent != null && inside(parent)) {
                val left = parent.listFiles() ?: break
                if (left.any { it.isDirectory || extension(it.name) !in PICTURES }) break
                left.forEach { it.delete() }
                if (!parent.delete()) break
                parent = parent.parentFile
            }
        }
        changes.intValue++
        return all
    }
}

/**
 * [block] with a MediaMetadataRetriever, released after. Not `use`: the retriever closes as an
 * AutoCloseable only from Android 10, and the legacy build runs on 8.
 */
internal inline fun <T> withRetriever(block: (MediaMetadataRetriever) -> T): T {
    val m = MediaMetadataRetriever()
    try {
        return block(m)
    } finally {
        runCatching { m.release() }
    }
}

/**
 * Songs Android cannot play itself (ALAC, AIFF, WMA), decoded once by FFmpeg ([Ps2FFmpeg]) to a WAV in
 * the cache, which the CD Player plays in their place. The last few are kept and the rest deleted: a
 * WAV is ten megabytes a minute. (As ARMSX3's XMB Mode keeps them.)
 */
internal object Ps2DecodedSongs {
    private const val KEEP = 3

    /** One decode at a time: a song asked for twice is decoded once, the second finding it done. */
    val thread = java.util.concurrent.Executors.newSingleThreadExecutor { Thread(it, "ps2-cd-decode") }.asCoroutineDispatcher()

    private fun dir(context: Context) = File(context.cacheDir, "ps2-cd/decoded").apply { mkdirs() }

    /** A song's size and time, so a changed file is decoded again: from the file, or for a document its provider. */
    private fun stamp(context: Context, id: String): String =
        if (!id.startsWith("content:")) File(id).let { "${it.length()}|${it.lastModified()}" }
        else runCatching {
            val columns = arrayOf(DocumentsContract.Document.COLUMN_SIZE, DocumentsContract.Document.COLUMN_LAST_MODIFIED)
            context.contentResolver.query(Uri.parse(id), columns, null, null, null)?.use { c ->
                if (c.moveToFirst()) "${c.getLong(0)}|${c.getLong(1)}" else null
            }
        }.getOrNull().orEmpty()

    private fun file(context: Context, id: String): File {
        val key = java.security.MessageDigest.getInstance("SHA-1").digest("$id|${stamp(context, id)}".toByteArray())
            .joinToString("") { "%02x".format(it) }.take(24)
        return File(dir(context), "$key.wav")
    }

    /** [item]'s WAV, decoded now if it has not been; null when FFmpeg cannot play it either. Slow: on [thread]. */
    fun decode(context: Context, item: Ps2Media.Item): File? {
        val out = file(context, item.id)
        if (out.length() > 44) {
            out.setLastModified(System.currentTimeMillis())
            return out
        }
        val tmp = File(out.path + ".tmp")
        val ok = Ps2Media.withPath(context, item.id) { Ps2FFmpeg.decodeSong(it, tmp.path) } == true
        if (!ok || !tmp.renameTo(out)) {
            android.util.Log.w("Ps2DecodedSongs", "could not decode ${item.name}")
            tmp.delete()
            return null
        }
        dir(context).listFiles()?.filter { it.extension == "wav" }?.sortedByDescending { it.lastModified() }?.drop(KEEP)?.forEach { it.delete() }
        return out
    }
}

/**
 * The CD Player's sound: an album played a track at a time through Android's own player, as the
 * console's CD player plays a disc: on through its tracks, in order or shuffled, once or over
 * again. A song it cannot play is decoded by FFmpeg first ([Ps2DecodedSongs]), and the next such
 * song while one plays. The menu's music holds while a CD plays.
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
        val token = ++starts
        if (Ps2Media.ffmpegOnly(item.name) || item.id in needsDecode) {
            startDecoded(ctx, item, token)
            return
        }
        val mp = MediaPlayer()
        val played = runCatching {
            mp.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            if (item.id.startsWith("content:")) mp.setDataSource(ctx, Uri.parse(item.id)) else mp.setDataSource(item.id)
            mp.setOnCompletionListener { onFinished() }
            mp.setOnErrorListener { _, _, _ ->
                // An M4A of ALAC opens, then fails once it plays where the phone has no decoder for
                // it: FFmpeg's turn, once a song, before it is given up on.
                if (Ps2FFmpeg.available && player === mp && item.id !in needsDecode) {
                    needsDecode += item.id
                    start(index)
                } else onFinished()
                true
            }
            mp.prepare()
            mp.start()
        }.isSuccess
        if (!played) {
            mp.release()
            // Read but not decodable here (ALAC in an M4A): FFmpeg's turn, and from the start next time.
            if (Ps2FFmpeg.available) {
                needsDecode += item.id
                startDecoded(ctx, item, token)
            } else state.value = State.STOPPED
            return
        }
        player = mp
        state.value = State.PLAYING
        Ps2Music.hold()
        decodeNext()
    }

    /** Which start of a track is the latest: a song still decoding when another starts is not played. */
    private var starts = 0
    /** Songs Android's own player could not play after all, for FFmpeg from the start next time. */
    private val needsDecode = HashSet<String>()
    private val scope = kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.SupervisorJob() + kotlinx.coroutines.Dispatchers.Main)

    /** [item] through FFmpeg: decoded to a WAV (at once when it has been before), then played as any song. */
    private fun startDecoded(ctx: Context, item: Ps2Media.Item, token: Int) {
        // The disc turns while the song is read, as the console's does while a disc spins up.
        state.value = State.PLAYING
        Ps2Music.hold()
        scope.launch {
            val wav = withContext(Ps2DecodedSongs.thread) { Ps2DecodedSongs.decode(ctx, item) }
            if (token != starts) return@launch
            val mp = MediaPlayer()
            val played = wav != null && runCatching {
                mp.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                mp.setDataSource(wav.path)
                mp.setOnCompletionListener { onFinished() }
                mp.setOnErrorListener { _, _, _ -> onFinished(); true }
                mp.prepare()
                mp.start()
            }.isSuccess
            if (!played) {
                mp.release()
                state.value = State.STOPPED
                return@launch
            }
            player = mp
            decodeNext()
        }
    }

    /** The next track in the order, when FFmpeg plays it, decoded while this one plays: no gap between them. */
    private fun decodeNext() {
        val ctx = appContext ?: return
        val at = order.indexOf(track.intValue)
        val next = (order.getOrNull(at + 1) ?: order.firstOrNull().takeIf { repeat.value == Repeat.ALL })?.let { tracks.value.getOrNull(it) } ?: return
        if (!Ps2Media.ffmpegOnly(next.name) && next.id !in needsDecode) return
        scope.launch(Ps2DecodedSongs.thread) { Ps2DecodedSongs.decode(ctx, next) }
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
        val p = player
        if (p == null) {
            // Still decoding: it does not start when done, and Play starts it again (decoded by then).
            if (state.value == State.PLAYING) { starts++; state.value = State.PAUSED }
            return
        }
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

    /** The order changed (Shuffle): the next tracks follow it. */
    fun reorder() {
        order = makeOrder(tracks.value.size, track.intValue)
    }

    /**
     * Track [index] of the CD in the player was deleted: the others keep their places in the order,
     * and the player stops if it was the one playing.
     */
    fun drop(index: Int) {
        val list = tracks.value
        if (index !in list.indices) return
        if (index == track.intValue) stop()
        tracks.value = list.filterIndexed { i, _ -> i != index }
        if (track.intValue > index) track.intValue -= 1
        track.intValue = track.intValue.coerceIn(0, (tracks.value.size - 1).coerceAtLeast(0))
        order = order.filter { it != index }.map { if (it > index) it - 1 else it }
    }

    private fun release() {
        // A song still decoding is not played once it is done.
        starts++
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
