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
}
