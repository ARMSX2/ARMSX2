package com.armsx2.ui.ps2

import android.content.Context
import androidx.compose.runtime.mutableIntStateOf
import com.armsx2.MemoryCardBackup
import com.armsx2.memcard.Ps2MemoryCard
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File

/**
 * Copying and deleting a save on a memory card, as the Browser's Copy and Delete do on the console.
 *
 * A folder card's saves are folders, changed as such. A file card (8 MB, as the console's) is
 * turned into a folder card by the core's own conversion, the save's folder is copied or removed
 * there, and the folder card is turned back into a file card; the new card is read back to check
 * the change is in it before it takes the old one's place, and the old one is kept first as a
 * snapshot in the card's backups (Memory Cards, Backups). The card's file system is only ever
 * written by the core.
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
    private fun formatted(card: File): Boolean = runCatching {
        val f = if (card.isDirectory) File(card, "_pcsx2_superblock") else card
        if (!f.isFile) return@runCatching false
        val head = ByteArray(28)
        f.inputStream().use { it.read(head) } == head.size && String(head, Charsets.US_ASCII) == "Sony PS2 Memory Card Format "
    }.getOrDefault(false)

    /** The core's own book-keeping in a folder card; not part of any save. */
    private fun isMeta(f: File) = f.name.startsWith("_pcsx2_")

    /** Copies save [folder] from card [from] to card [to]. Runs on a background thread. */
    fun copy(context: Context, from: File, folder: String, to: File): Result = work(context) { tmp ->
        // A save its game marked protected is not copied, as the console refuses it.
        if (Ps2MemoryCard.saveInfo(from, folder)?.protected == true) return@work Result.PROTECTED
        if (!formatted(to)) return@work Result.UNFORMATTED
        val src = open(from, File(tmp, "from")) ?: return@work Result.UNSUPPORTED
        val dst = open(to, File(tmp, "to")) ?: return@work Result.UNSUPPORTED
        val save = File(src, folder).takeIf { it.isDirectory } ?: return@work Result.FAILED
        if (File(dst, folder).exists()) return@work Result.EXISTS
        if (clusters(dst) + clusters(save) > CARD_CLUSTERS) return@work Result.NO_SPACE
        // A folder card is changed in place: it is kept as it was first.
        if (to.isDirectory && MemoryCardBackup.snapshot(context, to, MemoryCardBackup.Reason.MANUAL, null) == null) return@work Result.FAILED
        // A copy that stops partway (the storage full) leaves nothing of the save behind: half a save
        // in a folder card is a broken save to its game, and the next try would find it there.
        val copied = File(dst, folder)
        if (!runCatching { save.copyRecursively(copied, overwrite = false) }.getOrDefault(false)) {
            copied.deleteRecursively()
            return@work Result.FAILED
        }
        commit(context, to, dst, File(tmp, "out.ps2"), Result.NO_SPACE) { names -> folder in names }
    }

    /** Deletes save [folder] from card [card]. Runs on a background thread. */
    fun delete(context: Context, card: File, folder: String): Result = work(context) { tmp ->
        val dir = open(card, File(tmp, "card")) ?: return@work Result.UNSUPPORTED
        val save = File(dir, folder).takeIf { it.isDirectory } ?: return@work Result.FAILED
        if (card.isDirectory && MemoryCardBackup.snapshot(context, card, MemoryCardBackup.Reason.MANUAL, null) == null) return@work Result.FAILED
        if (!save.deleteRecursively()) return@work Result.FAILED
        commit(context, card, dir, File(tmp, "out.ps2"), Result.FAILED) { names -> folder !in names }
    }

    private inline fun work(context: Context, body: (File) -> Result): Result {
        // Never while a game has the cards open.
        if (com.armsx2.runtime.MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED) return Result.FAILED
        val tmp = File(context.cacheDir, "ps2-saves-${System.nanoTime()}").apply { mkdirs() }
        return try {
            runCatching { body(tmp) }.getOrDefault(Result.FAILED)
        } finally {
            tmp.deleteRecursively()
            changes.intValue++
        }
    }

    /**
     * The card's saves as folders: a folder card as it is, a file card turned into one at [into];
     * null for a file card that is not an 8 MB one.
     */
    private fun open(card: File, into: File): File? = when {
        card.isDirectory -> card
        card.length() != CARD_BYTES -> null
        NativeApp.memcardFileToFolder(card.absolutePath, into.absolutePath) -> into
        else -> null
    }

    /**
     * Puts the change into [card]: a folder card was changed in place; for a file card, [dir] is
     * turned back into one at [out], read back to check [check] holds for its saves ([unlike] when
     * it does not), the card is snapshotted, and the new card takes its place.
     */
    private fun commit(context: Context, card: File, dir: File, out: File, unlike: Result, check: (Set<String>) -> Boolean): Result {
        if (card.isDirectory) return Result.OK
        if (!NativeApp.memcardFolderToFile(dir.absolutePath, out.absolutePath) || out.length() != CARD_BYTES) return Result.FAILED
        val names = Ps2MemoryCard.saveNames(out).toSet()
        if (!check(names)) return unlike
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
