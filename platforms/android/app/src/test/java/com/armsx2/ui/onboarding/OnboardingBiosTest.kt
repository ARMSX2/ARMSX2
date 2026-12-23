// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.onboarding

import com.armsx2.BiosInfo
import com.armsx2.ui.bios.BiosImporter
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** What the setup wizard makes of an imported BIOS folder, and whether it lets the player go on. */
class OnboardingBiosTest {
    private val games = OnboardingUiState(gameFolders = listOf("content://games"), busy = true)

    private fun console(name: String) = BiosImporter.Imported(File("/bios", name), BiosInfo(0x0160, 6, "China", "China"))
    private fun arcade(name: String) = BiosImporter.Imported(File("/bios", name), BiosInfo(0x0100, 8, "System 256", "COH-H"))
    private fun companion(name: String, taken: Boolean = false) = BiosImporter.Imported(File("/bios", name), null, taken)

    private fun OnboardingUiState.after(vararg files: BiosImporter.Imported, ps1: Boolean = false) =
        withBiosFolder(BiosImporter.Folder(files.toList(), ps1))

    private fun OnboardingUiState.canLeave(step: SetupStep) = copy(page = steps.indexOf(step)).canContinue

    private fun assertSetup(finishes: Boolean, state: OnboardingUiState) {
        assertFalse(state.busy)
        assertEquals(finishes, state.canLeave(SetupStep.Bios))
        assertEquals(finishes, state.canLeave(SetupStep.Ready))
    }

    @Test fun theFirstConsoleBiosIsChosen() {
        val state = games.after(arcade("a256.bin"), console("jp.bin"), console("CN.bin"), companion("jp.nvm"))
        assertEquals("CN.bin", state.biosName)
        assertEquals(File("/bios", "CN.bin").absolutePath, state.selectedBiosPath)
        assertEquals(listOf("CN.bin", "jp.bin"), state.biosOptions.map { it.name })
        assertNull(state.error)
        assertSetup(finishes = true, state)
        assertFalse(state.copy(gameFolders = emptyList()).canLeave(SetupStep.Ready))
    }

    @Test fun anArcadeBiosAloneFinishesSetupAndIsNotChosen() {
        val state = games.after(arcade("a256.bin"), companion("a256.nvm"))
        assertSetup(finishes = true, state)
        assertNull(state.biosInfo)
        assertNull(state.selectedBiosPath)
        assertTrue(state.error.orEmpty(), state.error.orEmpty().startsWith("The BIOS of an arcade board was added"))
        // It is still there after a folder with nothing in it.
        assertSetup(finishes = true, state.after())
    }

    @Test fun anArcadeBiosLeavesTheChosenOneAlone() {
        val state = games.after(console("cn.bin")).after(arcade("a256.bin"))
        assertEquals("cn.bin", state.biosName)
        assertEquals(File("/bios", "cn.bin").absolutePath, state.selectedBiosPath)
        assertSetup(finishes = true, state)
    }

    @Test fun aFolderWithoutABiosDoesNotFinishSetup() {
        for (state in listOf(games.after(), games.after(ps1 = true), games.after(companion("cn.rom2")))) {
            assertSetup(finishes = false, state)
            assertFalse(state.error.isNullOrEmpty())
        }
    }

    @Test fun aFolderOfCompanionsForTheChosenBiosIsNotCalledEmpty() {
        val state = games.after(console("cn.bin")).after(companion("cn.rom2"))
        assertEquals("cn.bin", state.biosName)
        assertTrue(state.error.orEmpty(), "cn.rom2" in state.error.orEmpty())
        assertFalse(state.error.orEmpty(), "No valid PS2 BIOS" in state.error.orEmpty())
        assertSetup(finishes = true, state)
    }

    @Test fun aFolderOfCompanionsStillAsksForABiosWhenNoneIsChosen() {
        val state = games.after(companion("cn.rom2"))
        assertTrue(state.error.orEmpty(), "No valid PS2 BIOS" in state.error.orEmpty())
        assertSetup(finishes = false, state)
    }

    @Test fun aFileThatWasLeftAloneIsNamed() {
        val state = games.after(console("cn.bin"), companion("cn.nvm", taken = true), companion("cn.rom2"))
        assertEquals("cn.bin", state.biosName)
        assertTrue(state.error.orEmpty(), "cn.nvm" in state.error.orEmpty() && "cn.rom2" !in state.error.orEmpty())
    }
}
