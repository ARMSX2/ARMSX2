// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import com.armsx2.BiosInfo
import java.io.File
import java.io.InputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** What a BIOS import leaves in the BIOS folder, and which of it may become the BIOS in use. */
class BiosImporterTest {
    @get:Rule val root = TemporaryFolder()
    private lateinit var bios: File

    @Before fun emptyBiosFolder() {
        bios = File(root.root, "bios")
    }

    /** A file whose text says what it is: "console...", "arcade..." or "ps1...", anything else is no BIOS. */
    private class Source(override val name: String, private val text: String, private val breaksAfter: Int = Int.MAX_VALUE) : BiosSource {
        override fun probe(): BiosInfo? = when {
            text.startsWith("console") -> BiosInfo(0x0160, 6, "China", "China")
            text.startsWith("arcade") -> BiosInfo(0x0100, 8, "System 256", "COH-H")
            else -> null
        }
        override fun isPs1() = text.startsWith("ps1")
        override fun open(): InputStream = object : InputStream() {
            private var at = 0
            override fun read(): Int {
                if (at >= breaksAfter) throw java.io.IOException("the card was pulled out")
                return if (at < text.length) text[at++].code else -1
            }
        }
    }

    private fun import(vararg sources: Source, gameRuns: Boolean = false) = BiosImporter.importFolder(bios, sources.toList(), gameRuns)

    /** The BIOS folder: every file, with what is in it. */
    private fun folder(): Map<String, String> =
        bios.listFiles().orEmpty().associate { it.name to it.readText() }.toSortedMap()

    private fun selectable(found: BiosImporter.Folder) = found.imported.filter { it.selectable }.map { it.file.name }

    @Test fun aBiosBringsItsCompanionsUnderTheNameItGets() {
        val found = import(
            Source("SCPH 50009 (CN).rom2", "fonts"),
            Source("SCPH 50009 (CN).bin", "console cn"),
            Source("scph 50009 (cn).NVM", "clock"),
            Source("SCPH 50009 (CN).mec", "mechacon"),
            Source("SCPH 50009 (CN).rom1", "dvd"),
            Source("SCPH 50009 (CN).erom", "dvd 2"),
            Source("readme.txt", "hello"),
        )
        assertEquals(
            mapOf(
                "SCPH_50009__CN_.bin" to "console cn",
                "SCPH_50009__CN_.erom" to "dvd 2",
                "SCPH_50009__CN_.mec" to "mechacon",
                "SCPH_50009__CN_.nvm" to "clock",
                "SCPH_50009__CN_.rom1" to "dvd",
                "SCPH_50009__CN_.rom2" to "fonts",
            ),
            folder(),
        )
        assertEquals(listOf("SCPH_50009__CN_.bin"), selectable(found))
    }

    @Test fun aCompanionPickedOnItsOwnIsAddedAndNeverBecomesTheBios() {
        import(Source("cn.bin", "console cn"))
        val rom2 = BiosImporter.importFile(bios, Source("cn.rom2", "fonts"))
        assertFalse(rom2.selectable)
        assertFalse(rom2.taken)
        assertEquals(mapOf("cn.bin" to "console cn", "cn.rom2" to "fonts"), folder())
    }

    @Test fun aCompanionPickedOnItsOwnGetsTheNameTheCoreLooksFor() {
        import(Source("SCPH 50009.BIN", "console cn"))
        BiosImporter.importFile(bios, Source("scph 50009.ROM2", "fonts"))
        BiosImporter.importFile(bios, Source("scph 50009.bin.rom1", "dvd"))
        // Its BIOS may still be to come.
        BiosImporter.importFile(bios, Source("other one.NVM", "clock"))
        assertEquals(setOf("SCPH_50009.BIN", "SCPH_50009.rom2", "SCPH_50009.BIN.rom1", "other_one.nvm"), folder().keys)
    }

    @Test fun aSecondImportKeepsWhatTheConsoleSaved() {
        import(Source("cn.bin", "console cn"), Source("cn.nvm", "clock as dumped"), Source("cn.mec", "mechacon as dumped"))
        File(bios, "cn.nvm").writeText("clock the player set")
        File(bios, "cn.mec").writeText("mechacon in use")
        val found = import(
            Source("cn.nvm", "clock as dumped"),
            Source("cn.bin", "console cn"),
            Source("cn.mec", "mechacon as dumped"),
            Source("cn.rom2", "fonts"),
        )
        assertEquals(
            mapOf("cn.bin" to "console cn", "cn.mec" to "mechacon in use", "cn.nvm" to "clock the player set", "cn.rom2" to "fonts"),
            folder(),
        )
        assertEquals(listOf("cn.bin"), selectable(found))
        // The player hears which files are not the ones of that folder.
        assertEquals(listOf("cn.nvm", "cn.mec"), found.imported.filter { it.taken }.map { it.file.name })
        val message = folderMessage(found).orEmpty()
        assertTrue(message, "cn.nvm, cn.mec." in message)
    }

    @Test fun aFolderThatIsAllThereAlreadyRaisesNoMessage() {
        val files = arrayOf(Source("cn.bin", "console cn"), Source("cn.nvm", "clock"), Source("cn.rom2", "fonts"))
        assertNull(folderMessage(import(*files)))
        assertNull(folderMessage(import(*files)))
        assertEquals("No valid PS2 BIOS files found in that folder.", folderMessage(import(Source("readme.txt", "hello"))))
    }

    /** Companions have no row on the BIOS screen, so a message is the only sign of them. */
    @Test fun companionsWithoutABiosAreNamed() {
        import(Source("cn.bin", "console cn"))
        val picked = folderMessage(BiosImporter.Folder(listOf(BiosImporter.importFile(bios, Source("cn.rom2", "fonts"))), ps1 = false)).orEmpty()
        assertTrue(picked, "cn.rom2" in picked)
        assertEquals(picked, folderMessage(import(Source("cn.rom2", "fonts"))))
        File(bios, "cn.nvm").writeText("clock the player set")
        val message = folderMessage(import(Source("cn.rom1", "dvd"), Source("cn.erom", "dvd 2"), Source("cn.nvm", "clock as dumped"))).orEmpty()
        assertTrue(message, "cn.rom1, cn.erom" in message)
        assertFalse(message, "cn.nvm" in message.substringBefore("\n\n"))
        assertTrue(message, "cn.nvm. Yours were left as they are" in message)
    }

    @Test fun aNameInAnotherCaseIsTheSameName() {
        import(Source("cn.bin", "console cn"))
        File(bios, "cn.nvm").writeText("clock the player set")
        val found = import(Source("CN.BIN", "console cn"), Source("CN.NVM", "clock as dumped"))
        assertEquals(listOf("cn.bin"), selectable(found))
        import(Source("CN.BIN", "console other"))
        assertEquals(mapOf("CN (2).BIN" to "console other", "cn.bin" to "console cn", "cn.nvm" to "clock the player set"), folder())
    }

    @Test fun aPickedCompanionLeavesADifferentOneAloneUntilThePlayerAgrees() {
        import(Source("cn.bin", "console cn"))
        File(bios, "cn.nvm").writeText("clock the player set")
        assertFalse(BiosImporter.importFile(bios, Source("cn.nvm", "clock the player set")).taken)

        val left = BiosImporter.importFile(bios, Source("cn.nvm", "a backup"))
        assertTrue(left.taken)
        assertEquals("cn.nvm", left.file.name)
        assertEquals("clock the player set", File(bios, "cn.nvm").readText())

        assertFalse(BiosImporter.importFile(bios, Source("cn.nvm", "a backup"), replace = true).taken)
        assertEquals("a backup", File(bios, "cn.nvm").readText())
    }

    /** The console writes the clock and settings it holds to the .nvm when the game closes. */
    @Test fun theSettingsFileOfARunningConsoleIsNotReplaced() {
        import(Source("cn.bin", "console cn"), Source("cn.nvm", "clock"), Source("cn.rom2", "fonts"))
        val nvm = BiosImporter.importFile(bios, Source("cn.NVM", "a backup"), replace = true, gameRuns = true)
        assertTrue(nvm.taken)
        assertEquals("clock", File(bios, "cn.nvm").readText())
        assertFalse(BiosImporter.importFile(bios, Source("cn.rom2", "other fonts"), replace = true, gameRuns = true).taken)
        assertEquals("other fonts", File(bios, "cn.rom2").readText())
    }

    /** In the first session of a BIOS its .nvm is not on the storage yet. The console makes it when the game closes, over
     *  one that was imported meanwhile. */
    @Test fun aSettingsFileIsNotAddedWhileAGameRuns() {
        import(Source("cn.bin", "console cn"))
        val refused = runCatching { BiosImporter.importFile(bios, Source("cn.NVM", "a backup"), gameRuns = true) }
        assertEquals(setOf("cn.bin"), folder().keys)
        assertTrue(refused.exceptionOrNull()?.message.orEmpty(), "cn.nvm" in refused.exceptionOrNull()?.message.orEmpty())
        // The console reads the others at its start only.
        BiosImporter.importFile(bios, Source("cn.rom2", "fonts"), gameRuns = true)

        val message = folderMessage(import(Source("cn.bin", "console cn"), Source("cn.nvm", "a backup"), Source("cn.rom1", "dvd"), gameRuns = true)).orEmpty()
        assertEquals(setOf("cn.bin", "cn.rom1", "cn.rom2"), folder().keys)
        assertTrue(message, "cn.nvm" in message)
        assertFalse(message, "cn.rom1" in message)

        val alone = folderMessage(import(Source("cn.nvm", "a backup"), Source("cn.erom", "dvd 2"), gameRuns = true)).orEmpty()
        assertEquals(setOf("cn.bin", "cn.erom", "cn.rom1", "cn.rom2"), folder().keys)
        assertTrue(alone, "cn.erom" in alone.substringBefore("\n\n") && "cn.nvm" in alone.substringAfter("\n\n"))

        assertFalse(BiosImporter.importFile(bios, Source("cn.nvm", "a backup")).taken)
        assertEquals("a backup", File(bios, "cn.nvm").readText())
    }

    /** The BIOS that runs was in the BIOS folder before. */
    @Test fun aBiosThatIsNewBringsItsSettingsFileWhileAGameRuns() {
        import(Source("cn.bin", "console cn"))
        assertNull(folderMessage(import(Source("jp.bin", "console jp"), Source("jp.nvm", "clock jp"), gameRuns = true)))
        assertEquals("clock jp", folder()["jp.nvm"])
    }

    private fun installed() = bios.listFiles().orEmpty().filter { it.extension.lowercase() == "bin" }

    @Test fun aDeletedBiosTakesItsCompanionsAlongAndTheQuestionNamesThem() {
        import(Source("cn.bin", "console cn"), Source("jp.bin", "console jp"), Source("jp.nvm", "clock jp"))
        val companions = listOf("cn.nvm", "cn.mec", "cn.ROM1", "cn.rom2", "cn.erom", "CN.bin.rom1")
        companions.forEach { File(bios, it).writeText("of cn") }
        File(bios, "cn.txt").writeText("a note of the player's")
        File(bios, "cn 2.nvm").writeText("of another")

        val deletion = BiosImporter.deletion(File(bios, "cn.bin"), installed())
        for (name in companions + "cn.bin") assertTrue(deletion.question, name in deletion.question)
        assertFalse(deletion.question, "jp" in deletion.question || "cn.txt" in deletion.question || "cn 2" in deletion.question)
        // Nothing is gone before the answer, and a file that came after the question stays.
        assertEquals(11, folder().size)
        File(bios, "cn.bin.rom2").writeText("came later")
        assertNull(deletion.run())
        assertEquals(setOf("jp.bin", "jp.nvm", "cn.txt", "cn 2.nvm", "cn.bin.rom2"), folder().keys)
    }

    @Test fun aCompanionThatAnotherBiosUsesTooStays() {
        import(Source("cn.bin", "console cn"))
        File(bios, "CN.rom0.bin").writeText("console other")
        File(bios, "cn.rom0").writeText("console three")
        listOf("cn.nvm", "cn.bin.rom1").forEach { File(bios, it).writeText("of cn") }
        val deletion = BiosImporter.deletion(File(bios, "cn.bin"), installed() + File(bios, "cn.rom0"))
        assertFalse(deletion.question, "cn.nvm" in deletion.question)
        assertNull(deletion.run())
        assertEquals(setOf("CN.rom0.bin", "cn.rom0", "cn.nvm"), folder().keys)
    }

    @Test fun aBiosThatCannotBeDeletedKeepsItsCompanions() {
        import(Source("cn.bin", "console cn"), Source("cn.nvm", "clock"))
        val deletion = BiosImporter.deletion(File(bios, "cn.bin"), installed())
        // A folder with something in it, in the BIOS's place, is what a test can make undeletable.
        File(bios, "cn.bin").delete()
        File(bios, "cn.bin/inside").mkdirs()
        assertEquals("cn.bin", deletion.run()?.name)
        assertEquals("clock", File(bios, "cn.nvm").readText())
    }

    @Test fun anotherBiosOfTheSameNameStandsBesideTheFirstWithItsOwnCompanions() {
        import(Source("bios.bin", "console one"), Source("bios.nvm", "clock one"))
        val again = arrayOf(
            Source("bios.bin", "console two"),
            Source("bios.nvm", "clock two"),
            Source("bios.bin.rom1", "dvd two"),
        )
        val both = mapOf(
            "bios (2).bin" to "console two", "bios (2).bin.rom1" to "dvd two", "bios (2).nvm" to "clock two",
            "bios.bin" to "console one", "bios.nvm" to "clock one",
        )
        assertEquals(listOf("bios (2).bin"), selectable(import(*again)))
        assertEquals(both, folder())
        // The same folder once more finds that copy instead of making a third.
        assertEquals(listOf("bios (2).bin"), selectable(import(*again)))
        assertEquals(both, folder())
    }

    @Test fun aFolderOfCompanionsOnlyAddsThemToTheBiosTheyBelongTo() {
        val nothing = import(Source("cn.rom2", "fonts"), Source("cn.nvm", "clock"))
        assertTrue(nothing.imported.isEmpty())
        assertTrue(folder().isEmpty())

        import(Source("cn.bin", "console cn"))
        File(bios, "cn.nvm").writeText("clock the player set")
        val found = import(Source("cn.rom2", "fonts"), Source("cn.nvm", "clock"), Source("jp.rom2", "other fonts"))
        assertEquals(listOf("cn.rom2" to false, "cn.nvm" to true), found.imported.map { it.file.name to it.taken })
        assertTrue(selectable(found).isEmpty())
        assertEquals(mapOf("cn.bin" to "console cn", "cn.nvm" to "clock the player set", "cn.rom2" to "fonts"), folder())
    }

    @Test fun anArcadeBoardsBiosIsKeptButNeverBecomesTheConsoles() {
        val found = import(Source("a256.bin", "arcade"), Source("a256.nvm", "board"), Source("cn.bin", "console cn"))
        assertEquals(setOf("a256.bin", "a256.nvm", "cn.bin"), folder().keys)
        assertEquals(listOf("cn.bin"), selectable(found))
        assertFalse(BiosImporter.importFile(bios, Source("b246.bin", "arcade two")).selectable)
    }

    @Test fun aSingleRealBiosIsSelectable() {
        val one = BiosImporter.importFile(bios, Source("cn.bin", "console cn"))
        assertTrue(one.selectable)
        assertEquals(File(bios, "cn.bin"), one.file)
    }

    @Test fun ps1FilesAreNamedAsSuch() {
        assertTrue(folderMessage(import(Source("scph1001.bin", "ps1"))).orEmpty().startsWith("Those are PlayStation 1 BIOS files."))
        assertFalse(import(Source("readme.txt", "hello")).ps1)
        val failure = runCatching { BiosImporter.importFile(bios, Source("scph1001.bin", "ps1")) }.exceptionOrNull()
        assertTrue(failure?.message.orEmpty().startsWith("This is a PlayStation 1 BIOS."))
        assertTrue(folder().isEmpty())
    }

    @Test fun aCopyThatBreaksOffLeavesNothingBehind() {
        assertTrue(import(Source("cn.bin", "console cn", breaksAfter = 4)).imported.isEmpty())
        assertTrue(folder().isEmpty())

        import(Source("cn.bin", "console cn"))
        File(bios, "cn.nvm").writeText("clock the player set")
        assertNull(runCatching { BiosImporter.importFile(bios, Source("cn.nvm", "a backup", breaksAfter = 4), replace = true) }.getOrNull())
        assertNull(runCatching { BiosImporter.importFile(bios, Source("cn.nvm", ""), replace = true) }.getOrNull())
        assertEquals(mapOf("cn.bin" to "console cn", "cn.nvm" to "clock the player set"), folder())
    }
}
