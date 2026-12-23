package com.armsx2.bugreport

import android.content.ContextWrapper
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** What `report.json` says about the files that are not in a report. */
class ReportProblemsTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val root = "/storage/emulated/0/Android/data/com.armsx2/files"

    private fun collector() = ReportCollector(
        ContextWrapper(null),
        tmp.newFolder("report-1"),
        ReportOrigin(game = null, canCapture = false, driverId = "", driverName = ""),
        Scrubber(listOf(root), listOf("SomePlayer")),
    )

    private fun problems(collector: ReportCollector) = JSONObject().also { collector.putProblems(it) }

    @Test
    fun theTextOfAnErrorLosesItsPathsAndNames() {
        val c = collector()
        c.failed[ReportFiles.EMULOG] = Failure(CollectFailure.ERROR, "$root/logs/emulog.txt: open failed: EACCES (Permission denied)")
        c.failed[ReportFiles.GS_DUMP] = Failure(CollectFailure.ERROR, "/storage/1234-ABCD/SomePlayer/x.gs.zip (No space left on device)")
        c.noteError("Could not keep a copy of the graphics dump in snaps: /storage/emulated/0/SomePlayer/snaps/a.gs.zip")

        val json = problems(c)

        val failed = json.getJSONArray("failed")
        assertEquals("<data>/logs/emulog.txt: open failed: EACCES (Permission denied)", failed.getJSONObject(0).getString("reason"))
        assertEquals("<data>/<user>/x.gs.zip (No space left on device)", failed.getJSONObject(1).getString("reason"))
        assertEquals(
            "Could not keep a copy of the graphics dump in snaps: <data>/<user>/snaps/a.gs.zip",
            json.getJSONArray("errors").getString(0),
        )
        assertFalse(json.toString().contains("/storage/"))
    }

    @Test
    fun everyMissingFileIsListedWithItsKindAndAReason() {
        val c = collector()
        c.failed[ReportFiles.LOGCAT] = Failure(CollectFailure.UNAVAILABLE, "nothing to collect")
        c.failed[ReportFiles.SAVESTATE] = Failure(CollectFailure.MEMCARD)

        val failed = problems(c).getJSONArray("failed")

        assertEquals(2, failed.length())
        assertEquals("""{"name":"logcat.txt.gz","kind":"UNAVAILABLE","reason":"nothing to collect"}""".let(::JSONObject).toString(), failed.getJSONObject(0).toString())
        assertEquals("MEMCARD", failed.getJSONObject(1).getString("reason"))
    }
}
