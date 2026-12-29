package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.File

/** JVM tests for what the patch manager lists for a game, against what the core does with the same files. */
class InstalledPatchesTest {
    private fun loads(path: String, serial: String? = "SLUS-20312", crc: String? = "BB3D833A") =
        PatchRepo.loadsFor(File("/data/$path"), serial, crc)

    @Test
    fun cheatsOfEveryVersionOfTheDiscAreTheGames() {
        assertEquals(true, loads("cheats/SLUS-20312_BB3D833A.pnach"))
        assertEquals(true, loads("cheats/SLUS-20312_00000001 my codes.pnach"))
        assertEquals(true, loads("cheats/SLUS-20312_00000001.pnach", crc = null))
        assertEquals(true, loads("cheats/BB3D833A.pnach"))
    }

    @Test
    fun patchesOfAnotherVersionAreNot() {
        assertEquals(true, loads("patches/SLUS-20312_BB3D833A.pnach"))
        assertEquals(true, loads("patches/BB3D833A.pnach"))
        assertEquals(false, loads("patches/SLUS-20312_00000001.pnach"))
        assertEquals(false, loads("patches/SLUS-20312_BB3D833A.pnach", crc = null))
    }

    @Test
    fun anotherGamesFilesAreNot() {
        for (folder in listOf("cheats", "patches")) {
            assertEquals(false, loads("$folder/SLUS-20963_BB3D8000.pnach"))
            assertEquals(false, loads("$folder/00000001.pnach"))
            assertEquals(false, loads("$folder/my codes.pnach"))
            assertEquals(false, loads("$folder/SLUS-20312_BB3D833A.pnach", serial = null, crc = null))
        }
    }

    @Test
    fun aFileMadeForOneDiscNamesIt() {
        fun disc(name: String) = PatchRepo.discInName(File("/data/cheats/$name"))
        assertEquals("SLUS-20312" to "BB3D833A", disc("SLUS-20312_BB3D833A.pnach"))
        assertEquals("SLUS-20312" to "BB3D833A", disc("slus-20312_bb3d833a my codes-2.pnach"))
        assertEquals(null, disc("BB3D833A.pnach"))
        assertEquals(null, disc("SLUS-20312.pnach"))
        assertEquals(null, disc("my codes.pnach"))
        assertEquals("NM00012" to "00000000", disc("NM00012 my codes.pnach"))
    }

    @Test
    fun onlyAnArcadeGamesPatchesRunWithoutBeingListed() {
        assertEquals(true, PatchRepo.runsUnlisted(File("/data/patches/NM00012.pnach")))
        assertEquals(false, PatchRepo.runsUnlisted(File("/data/cheats/NM00012.pnach")))
        assertEquals(false, PatchRepo.runsUnlisted(File("/data/patches/SLUS-20312_BB3D833A.pnach")))
    }

    private val file = """
        gametitle=Final Fantasy X (SLUS-20312)
        patch=1,EE,00100000,word,1

        [Infinite Health]
        patch=1,EE,00100004,word,1

        [ Max Gil ] // a comment
        //patch=1,EE,00100008,word,1

        [Speed]
        //patch=1,EE,0010000c,word,1
        // Double speed
        patch=1,EE,00100010,word,2
    """.trimIndent()

    private fun shown(vararg enabledNames: String) =
        PatchRepo.asTheCoreRuns(PatchRepo.parseInstalled(file, "cheats").second, enabledNames.toSet())
            .filter { it.enabled }.map { it.name }

    @Test
    fun aCheatInASectionIsOnOnlyWhenTheListHasTheSection() {
        assertEquals(listOf("Unlabelled"), shown())
        assertEquals(listOf("Unlabelled", "Infinite Health"), shown("Infinite Health"))
        // Its own line is commented out, so the name alone does nothing.
        assertEquals(listOf("Unlabelled"), shown(" Max Gil "))
        // A note in a section is for some of its lines; the section is on while any of them is active.
        assertEquals(listOf("Unlabelled", "Speed", "Double speed"), shown("Speed"))
        assertEquals(listOf("Unlabelled"), shown("Double speed"))
    }

    private val none = emptyList<String>()

    @Test
    fun aSectionGoesOnAndOffByItsNameAlone() {
        assertEquals(file to listOf("Infinite Health"), PatchRepo.withSwitches(file, none, listOf(1), on = true))
        assertEquals(file to none, PatchRepo.withSwitches(file, listOf("Infinite Health"), listOf(1), on = false))
    }

    /** One patch with notes between its lines, one of them switched off by its author. */
    private val noted = "[Widescreen 16:9]\n// 3D\npatch=1,EE,00000001,word,1\n// Race HUD\npatch=1,EE,00000002,word,2\n" +
        "// Movies\n//patch=1,EE,00000003,word,3\n[Other]\npatch=1,EE,00000004,word,4\n"
    private val wide = listOf("Widescreen 16:9")

    @Test
    fun aSectionWithNotesIsOnePatch() {
        assertEquals(noted to wide, PatchRepo.withSwitches(noted, none, listOf(0), on = true))
        assertEquals(noted to none, PatchRepo.withSwitches(noted, wide, listOf(0), on = false))
        assertEquals(listOf(true, true, false, false),
            PatchRepo.asTheCoreRuns(PatchRepo.parseInstalled(noted, "").second, wide).map { it.enabled })
    }

    @Test
    fun aNotesSwitchIsForItsOwnLines() {
        val off = noted.replace("patch=1,EE,00000002", "//patch=1,EE,00000002")
        assertEquals(off to wide, PatchRepo.withSwitches(noted, wide, listOf(1), on = false))
        assertEquals(noted to wide, PatchRepo.withSwitches(off, wide, listOf(1), on = true))
        // Of a section that is off, it takes the section along.
        assertEquals(noted to wide, PatchRepo.withSwitches(noted, none, listOf(1), on = true))
        // With the last of its lines off, so is the section.
        val first = "[A]\npatch=1,EE,00000001,word,1\n// B\n//patch=1,EE,00000002,word,2\n"
        assertEquals("[A]\npatch=1,EE,00000001,word,1\n// B\npatch=1,EE,00000002,word,2\n" to listOf("A"),
            PatchRepo.withSwitches(first, listOf("A"), listOf(1), on = true))
        val last = first.replace("patch=1,EE,00000001", "//patch=1,EE,00000001").replace("//patch=1,EE,00000002", "patch=1,EE,00000002")
        assertEquals(none, PatchRepo.withSwitches(last, listOf("A"), listOf(1), on = false).second)
    }

    @Test
    fun aSectionSwitchedOffByAnOlderVersionComesBackWhole() {
        // It commented out the first lines only.
        val old = noted.replace("patch=1,EE,00000001", "//patch=1,EE,00000001")
        assertEquals(noted to wide, PatchRepo.withSwitches(old, none, listOf(0), on = true))
        val all = noted.replace("//patch=", "patch=")
        val allOff = all.replace("patch=1,EE,0000000[123]".toRegex()) { "//" + it.value }
        assertEquals(all to wide, PatchRepo.withSwitches(allOff, none, listOf(0), on = true))
    }

    @Test
    fun allOffLeavesTheSectionsAsTheyAreAndAllOnTurnsOnEverySwitch() {
        val everything = listOf(0, 1, 2, 3)
        assertEquals(noted to none, PatchRepo.withSwitches(noted, wide + "Other", everything, on = false))
        assertEquals(noted.replace("//patch=", "patch=") to wide + "Other", PatchRepo.withSwitches(noted, none, everything, on = true))
        val loose = "// A\npatch=1,EE,00000001,word,1\n// B\npatch=1,EE,00000002,word,2\n"
        assertEquals(loose.replace("patch=", "//patch=") to none, PatchRepo.withSwitches(loose, none, listOf(0, 1), on = false))
    }

    @Test
    fun cheatsWithTheSameNameKeepTheirOwnCodes() {
        val same = "// Player 2\npatch=1,EE,00000001,word,1\n// Player 2\npatch=1,EE,00000002,word,2\n"
        assertEquals(same.replace("patch=1,EE,00000002", "//patch=1,EE,00000002") to none,
            PatchRepo.withSwitches(same, none, listOf(1), on = false))
    }

    @Test
    fun linesKeepTheirIndentAndTheirComments() {
        val crlf = "\tpatch=1,EE,00000001,word,1 // x2\r\n"
        assertEquals("\t//patch=1,EE,00000001,word,1 // x2\n", PatchRepo.withSwitches(crlf, none, listOf(0), on = false).first)
        assertEquals(crlf, PatchRepo.withSwitches(crlf, none, listOf(0), on = true).first)
    }

    /** On the real files: each patch goes on with the lines its author left active, and off again with none
     *  of them changed. Only a first part that is commented out itself becomes active. */
    @Test
    fun everyBundledPatchGoesOnWholeAndOffAgain() {
        val zip = generateSequence(File("").absoluteFile) { it.parentFile }
            .map { File(it, "bin/resources-overlay/patches.zip") }.first { it.isFile }
        var sections = 0
        var firstPartOff = 0
        java.util.zip.ZipFile(zip).use { bundled ->
            for (entry in bundled.entries()) {
                val text = bundled.getInputStream(entry).use { it.readBytes().decodeToString() }
                val cheats = PatchRepo.parseInstalled(text, "patches").second
                for (i in cheats.indices) {
                    val group = cheats[i].group
                    if (!cheats[i].whole || group == null) continue
                    val (onText, on) = PatchRepo.withSwitches(text, none, listOf(i), on = true)
                    assertEquals(entry.name, listOf(group), on)
                    if (cheats[i].enabled) assertEquals(entry.name, text, onText) else firstPartOff++
                    assertEquals(entry.name, onText to none, PatchRepo.withSwitches(onText, on, listOf(i), on = false))
                    sections++
                }
            }
        }
        assertEquals(true, sections > 4000)
        assertEquals("$firstPartOff of $sections", true, firstPartOff < sections / 50)
    }
}
