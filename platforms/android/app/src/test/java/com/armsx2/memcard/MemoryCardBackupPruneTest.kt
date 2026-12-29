package com.armsx2.memcard

import com.armsx2.MemoryCardBackup
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.Calendar

/** Which memory card backups pruning keeps. The same cases as the core's memcard_backup_tests.cpp. */
class MemoryCardBackupPruneTest {
    private fun at(day: Int, hour: Int, minute: Int = 0): Long =
        Calendar.getInstance().apply { clear(); set(2026, Calendar.MARCH, day, hour, minute) }.timeInMillis

    private fun snapshot(takenAt: Long, contents: String) = MemoryCardBackup.Snapshot(
        File("$takenAt.zip"), "a.ps2", takenAt, MemoryCardBackup.Reason.SESSION, 1L, contents, true, null, false,
    )

    private fun prune(history: List<MemoryCardBackup.Snapshot>): List<MemoryCardBackup.Snapshot> {
        val keep = MemoryCardBackup.toKeep(history.sortedByDescending { it.takenAt })
        return history.filter { it.file in keep }
    }

    @Test
    fun tryingSeveralBackupsInOneAfternoonKeepsTheCardThePlayerHad() {
        var history = (5..9).map { snapshot(at(it, 12), "day $it") }
        var now = at(10, 12)
        fun back(contents: String) {
            history = prune(history + snapshot(++now, contents))
        }
        back("current")
        var live = "current"
        for (day in 9 downTo 5) {
            val restored = history.single { it.takenAt == at(day, 12) }.contentHash
            // A restore first backs up the card it replaces, and the next start backs up the restored one.
            back(live)
            live = restored
            back(live)
            assertTrue("lost after restoring the backup of day $day", history.any { it.contentHash == "current" })
        }
    }

    @Test
    fun aDayKeepsItsNewestSnapshotAlsoWhenItRepeatsAnOlderOne() {
        val history = (1..6).map { snapshot(at(it, 12), "card $it") } + listOf(
            snapshot(at(7, 8), "card 7"),
            snapshot(at(7, 12), "card 1"),
            snapshot(at(8, 10), "card 2"),
            snapshot(at(8, 11), "card 3"),
            snapshot(at(8, 12), "changed"),
        )
        assertTrue(prune(history).any { it.contentHash == "card 1" })
    }
}
