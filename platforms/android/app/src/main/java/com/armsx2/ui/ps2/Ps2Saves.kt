package com.armsx2.ui.ps2

import android.content.Context
import androidx.compose.runtime.mutableIntStateOf
import com.armsx2.MemoryCardBackup
import com.armsx2.memcard.Ps2MemoryCard
import com.armsx2.memcard.newerSaves
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File
import java.nio.ByteBuffer

/**
 * Copying and deleting a save on a memory card, as the Browser's Copy and Delete do on the console.
 *
 * A folder card's saves are folders, changed as such; a save copied to one is compared with its source
 * before it takes the place of the one there. A file card (8 MB, as the console's) is
 * turned into a folder card by the core's own conversion, the save's folder is copied or removed
 * there, and the folder card is turned back into a file card; the new card is read back to check
 * that the change is in it, and all else as it was, before it takes the old one's place, and the old
 * one is kept first as a snapshot in the card's backups (Memory Cards, Backups). The card's file
 * system is only ever written by the core.
 */
internal object Ps2Saves {
    enum class Result { OK, NO_SPACE, EXISTS, UNFORMATTED, UNSUPPORTED, PROTECTED, FAILED }

    /** Bumped after a change, so the Browser reads the cards again. */
    val changes = mutableIntStateOf(0)

    /** The size of an 8 MB file card with its ECC: 16384 pages of 512 + 16 bytes. */
    private const val CARD_BYTES = 16384L * 528L

    /** What a card holds for saves, in 1 KB clusters: the 8,000 KB the console reports free on an empty card. */
    private const val CARD_CLUSTERS = 8000L

    /** A card the console has formatted: its superblock starts with the format's name. */
    internal fun formatted(card: File): Boolean = runCatching {
        val f = if (card.isDirectory) File(card, "_pcsx2_superblock") else newerSaves(card) ?: card
        if (!f.isFile) return@runCatching false
        val head = ByteArray(28)
        f.inputStream().use { it.read(head) } == head.size && String(head, Charsets.US_ASCII) == "Sony PS2 Memory Card Format "
    }.getOrDefault(false)

    /** The core's own book-keeping in a folder card; not part of any save. */
    private fun isMeta(f: File) = f.name.startsWith("_pcsx2_")

    /** Whether save [folder] is on [card] already (Copy then asks whether to write over it, as the BIOS does). */
    fun has(card: File, folder: String): Boolean = runCatching { folder in Ps2MemoryCard.saveNames(card) }.getOrDefault(false)

    /**
     * Copies save [folder] from card [from] to card [to]; with [overwrite], a save of that name on [to]
     * is replaced (its card kept first, as every change here keeps it). Runs on a background thread.
     */
    fun copy(context: Context, from: File, folder: String, to: File, overwrite: Boolean = false): Result = work(context) { tmp ->
        // A save its game marked protected is not copied, as the console refuses it.
        if (Ps2MemoryCard.saveInfo(from, folder)?.protected == true) return@work Result.PROTECTED
        if (!formatted(to)) return@work Result.UNFORMATTED
        val src = open(from, File(tmp, "from")) ?: return@work unopened(from)
        val dst = open(to, File(tmp, "to")) ?: return@work unopened(to)
        val save = File(src, folder).takeIf { it.isDirectory } ?: return@work Result.FAILED
        val old = File(dst, folder)
        if (old.exists() && !overwrite) return@work Result.EXISTS
        // The save it replaces gives its room back.
        val freed = if (old.exists()) clusters(old) else 0L
        if (clusters(dst) - freed + clusters(save) > CARD_CLUSTERS) return@work Result.NO_SPACE
        // A folder card is changed in place: it is kept as it was first.
        if (to.isDirectory && MemoryCardBackup.snapshot(context, to, MemoryCardBackup.Reason.MANUAL, null) == null) return@work Result.FAILED
        if (!put(from, src, dst, folder)) return@work Result.FAILED
        commit(context, to, dst, File(tmp, "out.ps2"), folder, from)
    }

    /**
     * Puts save [folder] of card [from] on the folder card [to], in place of a save of that name. [src] is [from],
     * or the folder card made from it. False when it could not; [to] then has the saves it had.
     *
     * The copy is made under a name the core and the lists leave out, and compared with [from] there. Only then is
     * the save it replaces moved aside, under the name the core gives a deleted one, and deleted once the copy is
     * in its place.
     */
    internal fun put(from: File, src: File, to: File, folder: String): Boolean {
        val whole = wholeSave(from, folder) ?: return false
        val part = File(to, "_pcsx2_copy")
        val copied = File(part, folder)
        val save = File(to, folder)
        val replaced = File(to, "_pcsx2_deleted_$folder").takeIf { save.exists() }
        try {
            part.deleteRecursively()
            if (!runCatching { File(src, folder).copyRecursively(copied) }.getOrDefault(false)) return false
            if (wholeSave(part, folder) != whole) return false
            if (replaced != null) {
                replaced.deleteRecursively()
                if (!save.renameTo(replaced)) return false
            }
            if (!copied.renameTo(save)) {
                replaced?.renameTo(save)
                return false
            }
            replaced?.deleteRecursively()
            return true
        } finally {
            part.deleteRecursively()
        }
    }

    /**
     * Every folder and file of save [folder] on [card] by its path, with the names a folder card gives them. Null when
     * the save is not there or a part of it cannot be read.
     */
    private fun wholeSave(card: File, folder: String): Map<String, ByteBuffer>? = runCatching {
        val found = HashMap<String, ByteBuffer>()
        fun add(path: String, file: File) {
            if (file.isDirectory) {
                found["$path/"] = ByteBuffer.allocate(0)
                for (inside in file.listFiles()!!) if (!isMeta(inside)) add("$path/${inside.name}", inside)
            } else found[path] = ByteBuffer.wrap(file.readBytes())
        }
        if (card.isDirectory) add(folder, File(card, folder))
        else for ((path, bytes) in Ps2MemoryCard.contents(card)!!)
            if (path.startsWith("$folder/")) found[path.replace(notInFolderCards, "_")] = ByteBuffer.wrap(bytes!!)
        found.takeIf { "$folder/" in it }
    }.getOrNull()

    /** What the core writes as "_" in the names of a folder card (FileAccessHelper::CleanMemcardFilename). */
    private val notInFolderCards = Regex("""[\\%:|"<>]|[. ](?=[. ]*(/|$))""")

    /**
     * Formats [card] as the BIOS does when it opens a card that is not formatted: block 0 as the BIOS
     * writes it, the card's file system laid out from it by the core. Only a card that is not formatted
     * (a new one, or one with no file system at all); a folder card that still holds folders is left
     * alone, and the card is kept first as a snapshot in its backups. Runs on a background thread.
     */
    fun format(context: Context, card: File): Result = work(context) { tmp ->
        if (formatted(card)) return@work Result.OK
        if (card.isDirectory) {
            if (card.listFiles()?.any { !isMeta(it) } == true) return@work Result.UNSUPPORTED
            if (MemoryCardBackup.snapshot(context, card, MemoryCardBackup.Reason.MANUAL, null) == null) return@work Result.FAILED
            File(card, "_pcsx2_superblock").writeBytes(formattedBlock0())
            return@work if (formatted(card)) Result.OK else Result.FAILED
        }
        if (card.length() != CARD_BYTES) return@work Result.UNSUPPORTED
        val dir = File(tmp, "card").apply { mkdirs() }
        File(dir, "_pcsx2_superblock").writeBytes(formattedBlock0())
        val out = File(tmp, "out.ps2")
        if (!NativeApp.memcardFolderToFile(dir.absolutePath, out.absolutePath) || out.length() != CARD_BYTES) return@work Result.FAILED
        // Read back before it takes the card's place: formatted, and nothing on it.
        if (!formatted(out) || Ps2MemoryCard.saveNames(out).isNotEmpty()) return@work Result.FAILED
        replace(context, card, out)
    }

    /**
     * Block 0 of an 8 MB card as the BIOS's Format leaves it (byte for byte, from a card it formatted):
     * the superblock (version 1.2.0.0, 512-byte pages, 2 to a cluster, 16 to a block, 8,192 clusters,
     * allocatable 41 to 8,135, the root at 0, backup blocks 1,023 and 1,022, the indirect FAT at cluster
     * 8, no bad blocks, a PS2 card with ECC), the BIOS's own words after it, and the rest erased.
     */
    private fun formattedBlock0(): ByteArray {
        val b = ByteArray(8192) { 0xFF.toByte() }
        val buf = java.nio.ByteBuffer.wrap(b).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        val magic = "Sony PS2 Memory Card Format 1.2.0.0".toByteArray(Charsets.US_ASCII)
        for (i in 0 until 0x28) b[i] = if (i < magic.size) magic[i] else 0
        buf.putShort(0x28, 512).putShort(0x2A, 2).putShort(0x2C, 16).putShort(0x2E, 0xFF00.toShort())
        buf.putInt(0x30, 8192).putInt(0x34, 41).putInt(0x38, 8135).putInt(0x3C, 0).putInt(0x40, 1023).putInt(0x44, 1022)
        for (i in 0x48 until 0x50) b[i] = 0
        for (k in 0 until 32) buf.putInt(0x50 + 4 * k, if (k == 0) 8 else 0)
        for (k in 0 until 32) buf.putInt(0xD0 + 4 * k, -1)
        b[0x150] = 2; b[0x151] = 0x2B; b[0x152] = 0; b[0x153] = 0
        for ((k, v) in intArrayOf(0x400, 0x100, 8, -1, 0, 0, 0, 0x1F41, 0, 0).withIndex()) buf.putInt(0x154 + 4 * k, v)
        return b
    }

    /** Deletes save [folder] from card [card]. Runs on a background thread. */
    fun delete(context: Context, card: File, folder: String): Result = work(context) { tmp ->
        val dir = open(card, File(tmp, "card")) ?: return@work unopened(card)
        val save = File(dir, folder).takeIf { it.isDirectory } ?: return@work Result.FAILED
        if (card.isDirectory && MemoryCardBackup.snapshot(context, card, MemoryCardBackup.Reason.MANUAL, null) == null) return@work Result.FAILED
        if (!save.deleteRecursively()) return@work Result.FAILED
        commit(context, card, dir, File(tmp, "out.ps2"), folder, null)
    }

    private inline fun work(context: Context, body: (File) -> Result): Result {
        if (!com.armsx2.runtime.MainActivityRuntime.beginDataRootChange()) return Result.FAILED
        var tmp: File? = null
        return try {
            val working = File(context.cacheDir, "ps2-saves-${System.nanoTime()}").apply { mkdirs() }
            tmp = working
            runCatching { body(working) }.getOrDefault(Result.FAILED)
        } finally {
            tmp?.deleteRecursively()
            changes.intValue++
            com.armsx2.runtime.MainActivityRuntime.endDataRootChange()
        }
    }

    /**
     * The card's saves as folders: a folder card as it is, a file card turned into one at [into];
     * null for a file card that is not an 8 MB one, or that the core could not convert.
     */
    private fun open(card: File, into: File): File? = when {
        card.isDirectory -> card
        card.length() != CARD_BYTES -> null
        NativeApp.memcardFileToFolder(card.absolutePath, into.absolutePath) -> into
        else -> null
    }

    /** What to say of a [card] that [open] gave nothing for. */
    private fun unopened(card: File) = if (card.length() != CARD_BYTES) Result.UNSUPPORTED else Result.FAILED

    /**
     * Puts the change into [card]: a folder card was changed in place; for a file card, [dir] is
     * turned back into one at [out], read back to [check] the change to save [folder], the card is
     * snapshotted, and the new card takes its place.
     */
    private fun commit(context: Context, card: File, dir: File, out: File, folder: String, from: File?): Result {
        if (card.isDirectory) return Result.OK
        if (!NativeApp.memcardFolderToFile(dir.absolutePath, out.absolutePath) || out.length() != CARD_BYTES) return Result.FAILED
        val result = check(card, out, folder, from)
        return if (result == Result.OK) replace(context, card, out) else result
    }

    /**
     * Whether file card [new] can take the place of [old]: save [folder] was copied to it whole from card [from], or
     * deleted from it when [from] is null, and everything else on [old] is there byte for byte. The conversions
     * leave out what they have no room for, on the card or in the storage, without a word. What cannot be
     * read on [old] is already lost, so it does not keep the card from being changed.
     */
    internal fun check(old: File, new: File, folder: String, from: File?): Result {
        val now = Ps2MemoryCard.contents(new) ?: return Result.FAILED
        val save = "$folder/"
        if (from == null && save in now) return Result.FAILED
        if (from != null && save !in now) return Result.NO_SPACE
        val others = Ps2MemoryCard.contents(old)?.filterKeys { !it.startsWith(save) } ?: return Result.FAILED
        if (!others.all { (path, bytes) -> bytes == null || bytes.contentEquals(now[path]) }) return Result.FAILED
        if (from != null && wholeSave(new, folder) != (wholeSave(from, folder) ?: return Result.FAILED)) return Result.FAILED
        return Result.OK
    }

    /** [out] takes [card]'s place, the card kept first as a snapshot in its backups. */
    private fun replace(context: Context, card: File, out: File): Result {
        val kept = MemoryCardBackup.snapshot(context, card, MemoryCardBackup.Reason.MANUAL, null) ?: return Result.FAILED
        // Written beside the card and renamed over it, so the card is never half written.
        val part = File(card.parentFile, card.name + ".part")
        return runCatching {
            out.copyTo(part, overwrite = true)
            if (!part.renameTo(card)) {
                // A rename refused (some SD card mounts): written over the card instead, and the card
                // put back from the copy kept just now if that stops partway.
                runCatching { part.copyTo(card, overwrite = true) }.onFailure {
                    runCatching { MemoryCardBackup.restore(context, kept) }
                    throw it
                }
                part.delete()
            }
            Result.OK
        }.getOrElse {
            part.delete()
            Result.FAILED
        }
    }

    /**
     * The clusters a folder card's saves take, as the card's file system counts them: every file
     * in whole 1 KB clusters, every folder its entries at two to a cluster (with "." and "..").
     */
    private fun clusters(dir: File): Long {
        var n = 0L
        val kids = dir.listFiles()?.filterNot { isMeta(it) }.orEmpty()
        n += (kids.size + 2 + 1) / 2
        for (k in kids) n += if (k.isDirectory) clusters(k) else (k.length() + 1023) / 1024
        return n
    }
}
