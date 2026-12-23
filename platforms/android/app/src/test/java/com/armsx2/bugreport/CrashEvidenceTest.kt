package com.armsx2.bugreport

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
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
