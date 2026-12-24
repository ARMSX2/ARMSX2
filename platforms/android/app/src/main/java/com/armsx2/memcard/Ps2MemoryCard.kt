package com.armsx2.memcard

import com.armsx2.MemoryCardBackup
import java.io.Closeable
import java.io.File
import java.io.RandomAccessFile
import java.util.Calendar
import java.util.TimeZone

/**
 * One save folder on a PS2 memory card, as Memory Card Covers needs it: the folder name (which
 * carries the game's serial), when it was last written, and its files, read on demand from the
 * card it came from (so only while that card is open).
 */
class Ps2Save internal constructor(
    val folder: String,
    val modifiedMillis: Long,
    private val files: Map<String, () -> ByteArray?>,
) {
    val fileNames: Set<String> get() = files.keys

    /** A file's bytes, or null if it is missing or unreadable. Exact name first, then any case,
     *  since icon.sys names its icon files by hand and not every game got the case right. */
    fun read(name: String): ByteArray? {
        val reader = files[name] ?: files.entries.firstOrNull { it.key.equals(name, ignoreCase = true) }?.value
        return runCatching { reader?.invoke() }.getOrNull()
    }

    /** The disc serial the folder names, "BASLUS-20776spidermn" -> "SLUS-20776", or null. */
    val serial: String? get() = serialOf(folder)

    companion object {
        // A save folder is a two-letter region prefix (BA America, BE Europe, BI Japan...), then
        // the product code; whatever follows is the game's own.
        private val folderSerial = Regex("""^B[A-Z]([A-Z]{4})[-_]?(\d{3})\.?(\d{2})""")

        fun serialOf(folder: String): String? =
            folderSerial.find(folder.uppercase())?.let { "${it.groupValues[1]}-${it.groupValues[2]}${it.groupValues[3]}" }
    }
}

/**
 * The file beside [card] that has saves [card] lacks, or null. A card without the 16 spare bytes of each page is played from
 * a file that has them, "<name>x", and the core writes the card itself when it closes it. After a session that was cut short
 * that file stays until the next start. The core plays it on if it is whole and the card was not changed since, as by a
 * restored backup. It compares the times by the second. If the card is formatted and that file is not, the file is damaged,
 * and the core plays the card.
 */
internal fun newerSaves(card: File): File? = File(card.path + "x").takeIf {
    it.isFile && it.length() == card.length() / 512 * 528 && card.lastModified() / 1000 <= it.lastModified() / 1000 &&
        (MemoryCardBackup.verify(it) == MemoryCardBackup.Health.GOOD || MemoryCardBackup.verify(card) != MemoryCardBackup.Health.GOOD)
}

/**
 * Reads the saves on a PS2 memory card: a card image (.ps2, of any size, with or without the 16
 * bytes of ECC that follow each 512-byte page) or a PCSX2 folder card. Read-only and defensive: a
 * card that is unformatted, truncated or corrupt yields what it can, or nothing, and never throws.
 *
 * Images are read a page at a time rather than whole, since a card image can be 128 MB.
 */
object Ps2MemoryCard {
    private const val MAGIC = "Sony PS2 Memory Card Format "
    private const val PAGE = 512
    private const val ENTRY = 512
    private const val MODE_EXISTS = 0x8000
    private const val MODE_DIR = 0x0020
    private const val MODE_FILE = 0x0010
    private const val MODE_PROTECTED = 0x0008
    private const val MODE_PS1 = 0x1000

    /** A save folder's attributes when its card has no record of them: there, readable, writable, a folder. */
    private const val MODE_DEFAULT_DIR = 0x8427

    /** An open card. Its saves read their files from it, so use them before closing it. */
    interface Card : Closeable {
        fun saves(): List<Ps2Save>

        /** The space left for saves, in KB, as the console counts it; null when it can't be read. */
        fun freeKb(): Long? = null

        /** What the Browser's Information shows of save [folder]; null when it can't be read. */
        fun info(folder: String): SaveInfo? = null
    }

    /**
     * A save as the Browser's Information gives it: its size in KB as the card's file system
     * counts it (each file in whole 1 KB clusters, its folder's entries two to a cluster), and its
     * folder's attributes.
     */
    class SaveInfo(val sizeKb: Long, val mode: Int) {
        /** Copying it is refused (a game set it so). */
        val protected: Boolean get() = mode and MODE_PROTECTED != 0

        /** PS1 data kept on a PS2 card. */
        val ps1: Boolean get() = mode and MODE_PS1 != 0
    }

    /** What the Browser's Information shows of save [folder] on [file]; opens the card and closes it again. */
    fun saveInfo(file: File, folder: String): SaveInfo? = runCatching { open(file)?.use { it.info(folder) } }.getOrNull()

    /** Opens the card [file], with the saves it does not have yet when there are any ([newerSaves]). */
    fun open(file: File): Card? = runCatching {
        when {
            file.isDirectory -> FolderCard(file)
            file.isFile -> ImageCard.open(newerSaves(file) ?: file)
            else -> null
        }
    }.getOrNull()

    /** The names of the save folders on [file]; opens the card and closes it again. */
    fun saveNames(file: File): List<String> = open(file)?.use { card -> card.saves().map { it.folder } }.orEmpty()

    /**
     * Everything on the card image [file] by its path: "folder/name" to a file's bytes, "folder/" to none, and
     * null for a file or folder that cannot be read. Null when the image or its root folder cannot be read.
     */
    fun contents(file: File): Map<String, ByteArray?>? = runCatching { ImageCard.open(file)?.use { it.contents() } }.getOrNull()

    /** The space left on [file] for saves, in KB; opens the card and closes it again. */
    fun freeKb(file: File): Long? = runCatching { open(file)?.use { it.freeKb() } }.getOrNull()

    /** A PCSX2 folder card: one directory per save, plus the core's own bookkeeping files. */
    private class FolderCard(private val dir: File) : Card {
        override fun saves(): List<Ps2Save> =
            (dir.listFiles() ?: emptyArray()).filter { it.isDirectory && !it.name.startsWith("_pcsx2") }.map { save ->
                val files = (save.listFiles() ?: emptyArray()).filter { it.isFile && !it.name.startsWith("_pcsx2") }
                Ps2Save(
                    folder = save.name,
                    modifiedMillis = files.maxOfOrNull { it.lastModified() } ?: save.lastModified(),
                    files = files.associate { f -> f.name to { runCatching { f.readBytes() }.getOrNull() } },
                )
            }

        /**
         * A folder card's space as the file card it stands for would have it: the 8 MB card's
         * allocatable clusters less what its saves take (each file in whole 1 KB clusters, each
         * folder's entries two to a cluster).
         */
        override fun freeKb(): Long {
            fun used(d: File): Long {
                val kids = d.listFiles()?.filterNot { it.name.startsWith("_pcsx2") }.orEmpty()
                var n = (kids.size + 2 + 1L) / 2
                for (k in kids) n += if (k.isDirectory) used(k) else (k.length() + 1023) / 1024
                return n
            }
            return (FOLDER_ALLOC_CLUSTERS - used(dir) - BIOS_UNCOUNTED_KB).coerceAtLeast(0)
        }

        override fun info(folder: String): SaveInfo? {
            val save = File(dir, folder).takeIf { it.isDirectory } ?: return null
            fun clusters(d: File): Long {
                val kids = d.listFiles()?.filterNot { it.name.startsWith("_pcsx2") }.orEmpty()
                var n = (kids.size + 2 + 1L) / 2
                for (k in kids) n += if (k.isDirectory) clusters(k) else (k.length() + 1023) / 1024
                return n
            }
            // The core keeps each folder's own entry (its attributes first, little-endian) beside its files.
            val meta = File(save, "_pcsx2_meta_directory")
            val mode = runCatching {
                if (!meta.isFile) null else meta.inputStream().use { input ->
                    val b = ByteArray(4)
                    if (input.read(b) == 4) u16(b, 0) else null
                }
            }.getOrNull() ?: MODE_DEFAULT_DIR
            return SaveInfo(clusters(save), mode)
        }

        override fun close() = Unit
    }

    /** An 8 MB card's allocatable clusters, as a formatted card's superblock gives them. */
    private const val FOLDER_ALLOC_CLUSTERS = 8135L

    /**
     * What the BIOS leaves out when it counts an 8 MB card's free space: it shows 7,998 KB on a card it
     * has just formatted, where 8,134 clusters are free, and the same 136 less on every card after.
     */
    private const val BIOS_UNCOUNTED_KB = 136L

    private class ImageCard(
        private val raf: RandomAccessFile,
        private val stride: Int,
        private val pagesPerCluster: Int,
        private val clustersPerCard: Int,
        private val allocOffset: Int,
        private val allocEnd: Int,
        private val rootCluster: Int,
        private val ifcList: IntArray,
    ) : Card {
        private val clusterSize = PAGE * pagesPerCluster
        private val perCluster = clusterSize / 4
        private val pages = raf.length() / stride

        // The FAT's own clusters are read over and over while following chains; keep them.
        private val fatCache = HashMap<Int, ByteArray>()

        fun cluster(abs: Int): ByteArray? {
            if (abs < 0 || abs >= clustersPerCard) return null
            val out = ByteArray(clusterSize)
            for (i in 0 until pagesPerCluster) {
                val page = abs.toLong() * pagesPerCluster + i
                if (page >= pages) return null
                raf.seek(page * stride)
                raf.readFully(out, i * PAGE, PAGE)
            }
            return out
        }

        private fun cachedCluster(abs: Int): ByteArray? =
            fatCache[abs] ?: cluster(abs)?.also { if (fatCache.size < 4096) fatCache[abs] = it }

        /** The FAT entry for cluster [rel] (relative to the allocatable area), through the double
         *  indirection the format uses: ifc_list -> indirect FAT cluster -> FAT cluster. */
        fun fat(rel: Int): Int? {
            if (rel < 0) return null
            val fatIndex = rel / perCluster
            val indirect = ifcList.getOrNull(fatIndex / perCluster) ?: return null
            val fatCluster = cachedCluster(indirect)?.let { u32(it, (fatIndex % perCluster) * 4) } ?: return null
            return cachedCluster(fatCluster)?.let { u32(it, (rel % perCluster) * 4) }
        }

        /** [length] bytes of the chain that starts at [rel]. Bounded, so a looping FAT ends. */
        fun read(rel: Int, length: Int): ByteArray? {
            if (length < 0 || length.toLong() > clustersPerCard.toLong() * clusterSize) return null
            val out = ByteArray(length)
            var at = 0
            var c = rel
            var steps = 0
            while (at < length) {
                if (steps++ > clustersPerCard) return null
                val bytes = cluster(c + allocOffset) ?: return null
                val n = minOf(clusterSize, length - at)
                System.arraycopy(bytes, 0, out, at, n)
                at += n
                if (at >= length) break
                val e = fat(c) ?: return null
                // Bit 31 marks an allocated cluster; 0xFFFFFFFF ends the chain.
                if (e == -1 || e and Int.MIN_VALUE == 0) return null
                c = e and 0x7FFFFFFF
            }
            return out
        }

        private class Entry(val mode: Int, val length: Int, val cluster: Int, val name: String, val modified: Long)

        private fun entries(rel: Int, count: Int): List<Entry> = entriesOrNull(rel, count).orEmpty()

        private fun entriesOrNull(rel: Int, count: Int): List<Entry>? {
            if (count <= 0 || count > 4096) return null
            val raw = read(rel, count * ENTRY) ?: return null
            return (0 until count).map { i ->
                val o = i * ENTRY
                var end = o + 0x40
                while (end < o + 0x60 && raw[end].toInt() != 0) end++
                Entry(
                    mode = u16(raw, o),
                    length = u32(raw, o + 4),
                    cluster = u32(raw, o + 0x10),
                    name = String(raw, o + 0x40, end - (o + 0x40), Charsets.US_ASCII),
                    modified = timestamp(raw, o + 0x18),
                )
            }
        }

        override fun saves(): List<Ps2Save> = runCatching {
            // The root's own "." entry holds how many entries the root has.
            val rootCount = entries(rootCluster, 1).firstOrNull()?.length ?: return emptyList()
            entries(rootCluster, rootCount).drop(2)
                .filter { it.mode and MODE_EXISTS != 0 && it.mode and MODE_DIR != 0 }
                .map { dir ->
                    val files = entries(dir.cluster, dir.length).drop(2)
                        .filter { it.mode and MODE_EXISTS != 0 && it.mode and MODE_FILE != 0 }
                    Ps2Save(
                        folder = dir.name,
                        modifiedMillis = dir.modified,
                        files = files.associate { f -> f.name to { runCatching { read(f.cluster, f.length) }.getOrNull() } },
                    )
                }
        }.getOrDefault(emptyList())

        fun contents(): Map<String, ByteArray?>? {
            val out = LinkedHashMap<String, ByteArray?>()
            val seen = HashSet<Int>() // A damaged folder can lead back to one it is in.
            fun add(path: String, entries: List<Entry>) {
                for (e in entries.drop(2)) {
                    if (e.mode and MODE_EXISTS == 0) continue
                    if (e.mode and MODE_DIR != 0) {
                        val inside = if (seen.add(e.cluster)) entriesOrNull(e.cluster, e.length) else null
                        out["$path${e.name}/"] = inside?.let { ByteArray(0) }
                        add("$path${e.name}/", inside.orEmpty())
                    } else if (e.mode and MODE_FILE != 0) {
                        out[path + e.name] = read(e.cluster, e.length)
                    }
                }
            }
            val rootCount = entries(rootCluster, 1).firstOrNull()?.length ?: return null
            add("", entriesOrNull(rootCluster, rootCount) ?: return null)
            return out
        }

        override fun info(folder: String): SaveInfo? = runCatching {
            val rootCount = entries(rootCluster, 1).firstOrNull()?.length ?: return null
            val dir = entries(rootCluster, rootCount).drop(2)
                .firstOrNull { it.mode and MODE_EXISTS != 0 && it.mode and MODE_DIR != 0 && it.name == folder } ?: return null
            val files = entries(dir.cluster, dir.length).drop(2).filter { it.mode and MODE_EXISTS != 0 && it.mode and MODE_FILE != 0 }
            val size = files.sumOf { (it.length + 1023L) / 1024L } + (dir.length + 1L) / 2L
            SaveInfo(size, dir.mode)
        }.getOrNull()

        /**
         * Clusters of the allocatable area whose FAT entry is not in use, in KB, as the BIOS shows them:
         * on an 8 MB card it leaves [BIOS_UNCOUNTED_KB] of them out of its count.
         */
        override fun freeKb(): Long? {
            if (allocEnd !in 1..clustersPerCard) return null
            var free = 0L
            for (rel in 0 until allocEnd) {
                val e = fat(rel) ?: return null
                if (e and 0x80000000.toInt() == 0) free++
            }
            val kb = free * clusterSize / 1024
            return if (allocEnd.toLong() == FOLDER_ALLOC_CLUSTERS) (kb - BIOS_UNCOUNTED_KB).coerceAtLeast(0) else kb
        }

        override fun close() = raf.close()

        companion object {
            fun open(file: File): ImageCard? {
                val raf = RandomAccessFile(file, "r")
                val ok = runCatching {
                    val size = raf.length()
                    // 528-byte pages carry ECC after each 512 bytes of data; an image without it is
                    // a plain multiple of 512. Decided by size, as PCSX2 does.
                    val stride = when {
                        size % 528 == 0L && size / 528 >= 1024 -> 528
                        size % PAGE == 0L && size >= PAGE -> PAGE
                        else -> return@runCatching null
                    }
                    val sb = ByteArray(PAGE)
                    raf.seek(0)
                    raf.readFully(sb)
                    if (String(sb, 0, MAGIC.length, Charsets.US_ASCII) != MAGIC || u16(sb, 0x28) != PAGE) return@runCatching null
                    val ppc = u16(sb, 0x2A)
                    val clusters = u32(sb, 0x30)
                    if (ppc !in 1..16 || clusters !in 1..(1 shl 22)) return@runCatching null
                    ImageCard(
                        raf = raf,
                        stride = stride,
                        pagesPerCluster = ppc,
                        clustersPerCard = clusters,
                        allocOffset = u32(sb, 0x34),
                        allocEnd = u32(sb, 0x38),
                        rootCluster = u32(sb, 0x3C),
                        ifcList = IntArray(32) { u32(sb, 0x50 + it * 4) },
                    )
                }.getOrNull()
                if (ok == null) raf.close()
                return ok
            }
        }
    }

    internal fun u16(b: ByteArray, o: Int): Int = (b[o].toInt() and 0xFF) or ((b[o + 1].toInt() and 0xFF) shl 8)

    internal fun u32(b: ByteArray, o: Int): Int =
        (b[o].toInt() and 0xFF) or ((b[o + 1].toInt() and 0xFF) shl 8) or
            ((b[o + 2].toInt() and 0xFF) shl 16) or ((b[o + 3].toInt() and 0xFF) shl 24)

    /** A card timestamp: unused, sec, min, hour, day, month, then a 16-bit year, in Japan time. */
    private fun timestamp(b: ByteArray, o: Int): Long = runCatching {
        Calendar.getInstance(TimeZone.getTimeZone("Asia/Tokyo")).apply {
            clear()
            set(u16(b, o + 6), (b[o + 5].toInt() and 0xFF) - 1, b[o + 4].toInt() and 0xFF,
                b[o + 3].toInt() and 0xFF, b[o + 2].toInt() and 0xFF, b[o + 1].toInt() and 0xFF)
        }.timeInMillis
    }.getOrDefault(0L)
}
