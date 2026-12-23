package com.armsx2.bugreport

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** What the first moments of a launch keep of a crash ([CrashEvidence.preserveIn]), also when that launch is killed too. */
class CrashEvidenceTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private lateinit var root: File
    private lateinit var dir: File

    @Before
    fun makeFolders() {
        root = tmp.newFolder("data")
        File(root, "logs").mkdirs()
        dir = tmp.newFolder("crash-1000")
    }

    private val log get() = File(root, "logs/emulog.txt")
    private val raw get() = File(dir, "emulog.raw")
    private val packed get() = File(dir, ReportFiles.EMULOG)

    private val marker = CrashMarker.Marker(1000L, 42, "SCUS-97265", "R&C", "", "")

    private fun launch() = CrashEvidence.preserveIn(dir, root, marker, null, closedBySystem = false)

    /** A launch that is killed as it takes the log, before it is moved or right after. */
    private fun launchKilledAtTheLog(moved: Boolean) {
        val killed = IllegalStateException("killed")
        val end = runCatching {
            CrashEvidence.preserveIn(dir, root, marker, null, closedBySystem = false) { from, to ->
                if (moved) from.renameTo(to)
                throw killed
            }
        }
        assertSame(killed, end.exceptionOrNull())
    }

    @Test
    fun theCrashedRunsLogIsMovedIntoTheCrashFolder() {
        log.writeText("the crash\n")

        launch()

        assertEquals("the crash\n", raw.readText())
        assertFalse(log.exists())
        assertEquals(marker, CrashEvidence.readMarker(dir)!!.first)
    }

    @Test
    fun aLaunchKilledWhileCollectingDoesNotCostTheCrashedRunsLog() {
        log.writeText("the crash\n")
        launch()
        // The core opened a log for this launch, which was killed before the evidence was complete.
        log.writeText("start-up\n")

        launch()

        assertEquals("the crash\n", raw.readText())
        assertEquals("start-up\n", log.readText())
    }

    @Test
    fun aLaunchKilledBeforeItMovedTheLogLeavesItToTheNext() {
        log.writeText("the crash\n")
        launchKilledAtTheLog(moved = false)

        launch()

        assertFalse("the log is still where the core truncates it", log.exists())
        assertEquals("the crash\n", raw.readText())
        assertEquals(marker, CrashEvidence.readMarker(dir)!!.first)
    }

    @Test
    fun aLaunchKilledAfterItMovedTheLogKeepsIt() {
        log.writeText("the crash\n")
        launchKilledAtTheLog(moved = true)

        launch()

        assertEquals("the crash\n", raw.readText())
        assertEquals(marker, CrashEvidence.readMarker(dir)!!.first)
    }

    @Test
    fun theLogStaysWhereItIsWhenTheMarkerCannotBeWritten() {
        log.writeText("the crash\n")
        // A folder in the marker's place stands for a write that fails, as with the storage full.
        File(dir, "marker.json.partial").mkdir()

        assertTrue(runCatching { launch() }.isFailure)

        // LogBackup then makes it the backup that a later report sends.
        assertEquals("the crash\n", log.readText())
        assertFalse(raw.exists())
    }

    @Test
    fun aLogThatIsAlreadyPackedIsNotReplacedByTheNextLaunchsOwn() {
        log.writeText("the crash\n")
        launch()
        raw.delete()
        packed.writeText("the crash, packed")
        log.writeText("start-up\n")

        launch()

        // A raw log here would be packed over the good one.
        assertFalse(raw.exists())
        assertEquals("the crash, packed", packed.readText())
        assertEquals("start-up\n", log.readText())
    }

    @Test
    fun aCrashWithNoLogDoesNotTakeTheNextLaunchsOwn() {
        launch()
        log.writeText("start-up\n")

        launch()

        assertFalse(raw.exists())
        assertTrue(log.exists())
    }
}
