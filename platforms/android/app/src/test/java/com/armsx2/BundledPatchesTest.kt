package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Test

/** JVM tests for how the patches compiled into the core are turned into the browser's list. */
class BundledPatchesTest {
    private val us = "SLUS-20312_BB3D833A.pnach" to """
        gametitle=Final Fantasy X (SLUS-20312)

        [Widescreen 16:9]
        gsaspectratio=16:9
        patch=1,EE,001a51cc,word,3c013f19

        [Disable Depth of Field]
        description=Turns off the blur on distant scenery.
        patch=1,EE,00118308,word,03e00008 // return before the blur is drawn
        patch=1,EE,0011830c,word,00000000
    """.trimIndent()

    @Test
    fun oneFileGivesItsTitlePatchesAndCrc() {
        val (title, entries, crc) = PatchRepo.patchesFromFiles("SLUS-20312", listOf(us))
        assertEquals("Final Fantasy X (SLUS-20312)", title)
        assertEquals(listOf("Widescreen 16:9", "Disable Depth of Field"), entries.map { it.name })
        assertEquals("BB3D833A", crc)
    }

    @Test
    fun twoRevisionsGiveEachNameOnceAndTheFirstCrc() {
        val other = "SLUS-20312_00000001.pnach" to
            "gametitle=Another revision\n[Widescreen 16:9]\npatch=1,EE,00000000,word,1\n[60 FPS]\npatch=1,EE,00000004,word,1\n"
        val (title, entries, crc) = PatchRepo.patchesFromFiles("SLUS-20312", listOf(us, other))
        assertEquals("Final Fantasy X (SLUS-20312)", title)
        assertEquals(listOf("Widescreen 16:9", "Disable Depth of Field", "60 FPS"), entries.map { it.name })
        assertEquals("BB3D833A", crc)
    }

    // The same patch at different addresses, as real versions of one disc have it.
    private val second = "SLUS-20312_00000001.pnach" to
        "gametitle=Another revision\n[Widescreen 16:9]\npatch=1,EE,00000008,word,1\n"

    @Test
    fun aVersionGetsItsOwnPatchAndNotTheFirstVersions() {
        val (title, entries, crc) = PatchRepo.patchesForVersion("SLUS-20312", "00000001", listOf(us, second))
        assertEquals("Another revision", title)
        assertEquals(listOf("Widescreen 16:9"), entries.map { it.name })
        assertEquals(true, "00000008" in entries.single().body)
        assertEquals(false, entries.single().otherVersion)
        assertEquals("00000001", crc)
    }

    @Test
    fun anUnknownVersionGetsTheOthersMarked() {
        val (_, entries, _) = PatchRepo.patchesForVersion("SLUS-20312", "DEADBEEF", listOf(us, second))
        assertEquals(listOf("Widescreen 16:9", "Disable Depth of Field"), entries.map { it.name })
        assertEquals(listOf(true, true), entries.map { it.otherVersion })
    }

    @Test
    fun noFilesGiveNothing() {
        assertEquals(Triple("", emptyList<PatchRepo.Entry>(), ""), PatchRepo.patchesFromFiles("SLUS-20312", emptyList()))
    }
}
