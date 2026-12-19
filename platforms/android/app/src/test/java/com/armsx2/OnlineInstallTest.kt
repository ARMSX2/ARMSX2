package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class OnlineInstallTest {
    @get:Rule val root = TemporaryFolder()

    @Test fun keepLocalEditsAndEnableOnlyNewGroups() {
        for (folder in listOf("cheats", "patches")) {
            val dir = root.newFolder(folder)
            val local = File(dir, "SLUS-12345_ABCD1234.pnach")
            val original = "// keep me\r\n[Local] // disabled\r\n//patch=1,EE,0,word,1\r\n"
            local.writeText(original)
            File(dir, "ABCD1234-other.pnach").writeText("[CRC]\n")
            File(dir, "SLUS-12345_00000000.pnach").writeText("[Revision]\n")
            fun install() = PatchRepo.installOnline(dir, "SLUS-12345", "ABCD1234", "Game",
                listOf("Local", "CRC", "Revision", "New", "New").map {
                    PatchRepo.Entry(it, "", "[$it]\npatch=1,EE,0,word,1", folder)
                }).map { it.name }
            assertEquals(if (folder == "cheats") listOf("New") else listOf("Revision", "New"), install())
            assertEquals(original, local.readText())
            val online = dir.listFiles()!!.single { it.name.startsWith("SLUS-12345_ABCD1234-online-") }
            assertEquals("pnach", online.extension)
            val edited = online.readText().replace("patch=", "//patch=") + "// manual edit"
            online.writeText(edited)
            assertEquals(emptyList<String>(), install())
            assertEquals(edited, online.readText())
            check(online.delete())
            assertEquals(original, local.readText())
            assertEquals(3, dir.listFiles()!!.size)
        }
    }
}
