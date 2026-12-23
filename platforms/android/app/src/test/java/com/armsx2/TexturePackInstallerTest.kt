package com.armsx2

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class TexturePackInstallerTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun recognizesKtxTexturesCaseInsensitively() {
        // The policy itself moved to TextureArchivePath so ZIP and tar extraction share it.
        assertTrue(TextureArchivePath.isTextureFile("texture.ktx"))
        assertTrue(TextureArchivePath.isTextureFile("nested/TEXTURE.KTX"))
        assertFalse(TextureArchivePath.isTextureFile("texture.ktx2"))
        assertFalse(TextureArchivePath.isTextureFile("texture.ktx.txt"))
    }

    @Test
    fun tarPathsValidate() {
        // The producer's leading "./" is stripped; traversal and absolute paths are refused.
        assertTrue(TextureArchivePath.validateTarPath("./replacements/a.ktx") == "replacements/a.ktx")
        assertTrue(TextureArchivePath.validateTarPath("./") == "")
        assertTrue(TextureArchivePath.validateTarPath("/etc/passwd") == null)
        assertTrue(TextureArchivePath.validateTarPath("replacements/../../x") == null)
        assertTrue(TextureArchivePath.validateTarPath("a//b") == null)
        assertTrue(TextureArchivePath.validateTarPath("a/" + "c".repeat(300)) == null)
    }

    @Test
    fun collisionKeyIsNfcAndLocaleIndependent() {
        val a = TextureArchivePath.collisionKey("Replacements/Tür.ktx")
        val b = TextureArchivePath.collisionKey("replacements/tür.ktx") // decomposed ü
        assertTrue(a == b)
        // Locale-independent: Turkish "I" must not dot itself, regardless of device locale.
        assertTrue(TextureArchivePath.collisionKey("FILE.KTX") == TextureArchivePath.collisionKey("file.ktx"))
    }

    // ---- What a folder holds ----

    @Test
    fun contentsChangeWithEveryFileAndNotWithTheFoldersName() {
        val pack = File(gameFolder(), "replacements")
        val before = TexturePackInstaller.contentsOf(pack)
        val moved = File(pack.parentFile, "elsewhere")
        assertTrue(pack.renameTo(moved))
        assertEquals(before, TexturePackInstaller.contentsOf(moved))

        val added = File(moved, "sub/mine.png")
        added.writeText("mine")
        assertNotEquals(before, TexturePackInstaller.contentsOf(moved))
        assertTrue(added.delete())
        assertEquals(before, TexturePackInstaller.contentsOf(moved))

        // Another texture of the same size under the same name, as two DXT textures of one size are.
        val replaced = File(moved, "a.ktx")
        val time = replaced.lastModified()
        replaced.writeText("b")
        assertTrue(replaced.setLastModified(time + 60_000))
        assertNotEquals(before, TexturePackInstaller.contentsOf(moved))
        assertTrue(replaced.setLastModified(time))
        assertTrue(File(moved, "sub/b.ktx").delete())
        assertNotEquals(before, TexturePackInstaller.contentsOf(moved))
    }

    // ---- Installing over textures that are there ----

    /** A catalog pack as an install unpacks it, ready to be moved into place. */
    private fun stagedPack(): File {
        val staged = File(tmp.newFolder("staging"), "out")
        File(staged, "sub").mkdirs()
        File(staged, "new.ktx").writeText("new")
        File(staged, "sub/b.ktx").writeText("new b")
        return staged
    }

    private fun filesIn(dir: File): Map<String, String> =
        dir.walkTopDown().filter(File::isFile).associate { it.relativeTo(dir).path to it.readText() }

    private val newPack = mapOf("new.ktx" to "new", "sub/b.ktx" to "new b")
    private val oldFiles = mapOf("a.ktx" to "a", "sub/b.ktx" to "b")

    /** The pack landed, and [files] are in a folder beside it that is named after the player. */
    private fun assertKept(game: File, placed: TexturePackInstaller.Placed, files: Map<String, String>) {
        assertTrue(placed.ok)
        assertEquals(newPack, filesIn(File(game, "replacements")))
        val kept = placed.kept
        assertNotNull("the folder was not kept", kept)
        assertEquals(game, kept!!.parentFile)
        assertTrue(kept.name, Regex("""replacements\.user-\d{8}-\d{6}(-\d+)?""").matches(kept.name))
        assertEquals(files, filesIn(kept))
    }

    @Test
    fun texturesNoInstallPutThereAreKept() {
        val game = gameFolder()
        val placed = TexturePackInstaller.putInPlace(stagedPack(), File(game, "replacements"), emptySet())
        assertKept(game, placed, oldFiles)
    }

    @Test
    fun aPackWithTexturesAddedToItIsKept() {
        val game = gameFolder()
        val folder = File(game, "replacements")
        val recorded = setOf(TexturePackInstaller.contentsOf(folder))
        File(folder, "sub/mine.png").writeText("mine")
        val placed = TexturePackInstaller.putInPlace(stagedPack(), folder, recorded)
        assertKept(game, placed, oldFiles + ("sub/mine.png" to "mine"))
    }

    @Test
    fun aPackRecordedWithoutItsContentsIsKept() {
        // What a record from an older version reads back as: it cannot vouch for the folder.
        val game = gameFolder()
        val placed = TexturePackInstaller.putInPlace(stagedPack(), File(game, "replacements"), setOf(""))
        assertKept(game, placed, oldFiles)
    }

    @Test
    fun aPackNobodyTouchedIsReplaced() {
        val game = gameFolder()
        val folder = File(game, "replacements")
        val recorded = setOf("another pack's", TexturePackInstaller.contentsOf(folder))
        assertEquals(TexturePackInstaller.Placed(true), TexturePackInstaller.putInPlace(stagedPack(), folder, recorded))
        assertEquals(newPack, filesIn(folder))
        assertEquals(listOf("replacements"), game.list()!!.toList())
        assertEquals(listOf(game.name), game.parentFile!!.list()!!.toList())
    }

    @Test
    fun anEmptyOrMissingFolderLeavesNothingToKeep() {
        // The core makes an empty one when it dumps a game's textures.
        val game = gameFolder()
        val folder = File(game, "replacements")
        folder.deleteRecursively()
        assertTrue(folder.mkdirs())
        assertEquals(TexturePackInstaller.Placed(true), TexturePackInstaller.putInPlace(stagedPack(), folder, emptySet()))
        assertEquals(newPack, filesIn(folder))
        assertEquals(listOf("replacements"), game.list()!!.toList())

        val other = File(File(game.parentFile, "SLUS-20946"), "replacements")
        val staged = File(tmp.root, "again").apply { mkdirs() }
        File(staged, "x.ktx").writeText("x")
        assertEquals(TexturePackInstaller.Placed(true), TexturePackInstaller.putInPlace(staged, other, emptySet()))
        assertEquals(mapOf("x.ktx" to "x"), filesIn(other))
    }

    @Test
    fun aPackThatCannotBeMovedInLeavesTheOldTexturesWhereTheyWere() {
        val game = gameFolder()
        val folder = File(game, "replacements")
        val missing = File(tmp.root, "never-unpacked")
        assertEquals(TexturePackInstaller.Placed(false), TexturePackInstaller.putInPlace(missing, folder, emptySet()))
        assertEquals(oldFiles, filesIn(folder))
        assertEquals(listOf("replacements"), game.list()!!.toList())

        val recorded = setOf(TexturePackInstaller.contentsOf(folder))
        assertEquals(TexturePackInstaller.Placed(false), TexturePackInstaller.putInPlace(missing, folder, recorded))
        assertEquals(oldFiles, filesIn(folder))
        assertEquals(listOf("replacements"), game.list()!!.toList())
    }

    @Test
    fun texturesAnInterruptedInstallMovedAsideAreKept() {
        // The app was killed between moving the old folder aside and moving the new one in.
        val game = gameFolder()
        assertTrue(File(game, "replacements").renameTo(File(game, "replacements.old")))
        val placed = TexturePackInstaller.putInPlace(stagedPack(), File(game, "replacements"), emptySet())
        assertKept(game, placed, oldFiles)
    }

    @Test
    fun aSecondFolderAsideIsNeverDeletedForTheFirst() {
        // An install that could not put the old folder back leaves it aside, beside textures added since.
        val game = gameFolder()
        File(game, "replacements.old").mkdirs()
        File(game, "replacements.old/mine.png").writeText("mine")
        val placed = TexturePackInstaller.putInPlace(stagedPack(), File(game, "replacements"), emptySet())
        assertKept(game, placed, oldFiles)
        assertEquals(mapOf("mine.png" to "mine"), filesIn(File(game, "replacements.old")))
    }

    @Test
    fun twoFoldersKeptInOneSecondBothSurvive() {
        val game = gameFolder()
        val folder = File(game, "replacements")
        val first = TexturePackInstaller.putInPlace(stagedPack(), folder, emptySet())
        val again = File(tmp.root, "again").apply { mkdirs() }
        File(again, "x.ktx").writeText("x")
        val second = TexturePackInstaller.putInPlace(again, folder, emptySet())
        assertNotNull(first.kept)
        assertNotNull(second.kept)
        assertEquals(oldFiles, filesIn(first.kept!!))
        assertEquals(newPack, filesIn(second.kept!!))
    }

    // ---- Removing a pack ----

    /** `textures/SLES-53058/replacements` holding a small pack, one level nested. */
    private fun gameFolder(): File {
        val game = File(tmp.newFolder("textures"), "SLES-53058")
        File(game, "replacements/sub").mkdirs()
        File(game, "replacements/a.ktx").writeText("a")
        File(game, "replacements/sub/b.ktx").writeText("b")
        return game
    }

    @Test
    fun removeTakesThePackAndAnOldCopyButKeepsDumps() {
        val game = gameFolder()
        File(game, "replacements.old").mkdirs()
        File(game, "replacements.old/c.ktx").writeText("c")
        File(game, "dumps").mkdirs()
        File(game, "dumps/d.png").writeText("d")

        assertTrue(TexturePackInstaller.removePack(game))
        assertFalse(File(game, "replacements").exists())
        assertFalse(File(game, "replacements.old").exists())
        assertTrue(File(game, "dumps/d.png").isFile)
        assertEquals(listOf("SLES-53058"), game.parentFile!!.list()!!.toList())
    }

    @Test
    fun removeDropsTheGameFolderOnceItIsEmpty() {
        val game = gameFolder()
        assertTrue(TexturePackInstaller.removePack(game))
        assertFalse(game.exists())
        assertEquals(0, game.parentFile!!.list()!!.size)
    }

    @Test
    fun aFileThatWillNotDeleteStillTakesThePackOutOfUse() {
        // Root ignores the permission this relies on.
        assumeFalse(System.getProperty("user.name") == "root")
        val game = gameFolder()
        val textures = game.parentFile!!
        val stuck = File(game, "replacements/sub")
        // b.ktx inside it can no longer be deleted. Windows cannot take write access from a directory.
        assumeTrue(stuck.setWritable(false))
        try {
            assertTrue(TexturePackInstaller.removePack(game))
            assertFalse(File(game, "replacements").exists())
            val leftover = textures.listFiles()!!.filter { it.name.startsWith(".deleting-") }
            assertEquals(1, leftover.size)

            // Once the file can go, the sweep finishes the job.
            leftover.single().walkTopDown().forEach { it.setWritable(true) }
            TexturePackInstaller.sweepRemovedPacks(textures)
            assertTrue(textures.listFiles()!!.none { it.name.startsWith(".deleting-") })
        } finally {
            textures.walkTopDown().forEach { it.setWritable(true) }
        }
    }
}
