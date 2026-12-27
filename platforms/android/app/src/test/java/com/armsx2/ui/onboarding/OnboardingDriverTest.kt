// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.onboarding

import com.armsx2.CustomDriver
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** What the setup's driver page shows for the release list of the driver it offers. */
class OnboardingDriverTest {
    private fun pack(tag: String) = CustomDriver.RemoteDriver(
        id = tag, releaseName = "malisx2 $tag", assetName = "$tag.zip", tagName = tag, publishedAt = "",
        assetUrl = "", sizeBytes = 0,
    )

    private val withDriverPage = OnboardingUiState(steps = SetupStep.entries.toList(), driverSource = "ARMSX2 · MaliSX2")

    @Test fun theNewestReleaseIsOffered() {
        val state = withDriverPage.withDriverPacks(listOf(pack("v0.8.0"), pack("v0.7.3")))
        assertEquals("v0.8.0", state.driverPack?.tagName)
        assertEquals(DriverStage.Ready, state.driverStage)
        assertEquals(withDriverPage.steps, state.steps)
    }

    /** It asks the player to check the connection and try again. */
    @Test fun aListThatCannotBeReadIsSaidToBe() {
        val state = withDriverPage.withDriverPacks(null)
        assertEquals(DriverStage.Unreachable, state.driverStage)
        assertNull(state.driverPack)
        assertEquals(withDriverPage.steps, state.steps)
    }

    /** The page says that there is a driver for this GPU, so it goes. Where the player is he stays, or he goes on to the next page. */
    @Test fun withoutAReleaseForThisGpuThereIsNoDriverPage() {
        for (steps in listOf(SetupStep.entries.toList(), SetupStep.entries - SetupStep.SecondScreen)) for (step in steps) {
            val state = withDriverPage.copy(steps = steps, page = steps.indexOf(step)).withDriverPacks(emptyList())
            assertEquals(steps - SetupStep.Driver, state.steps)
            assertEquals(if (step == SetupStep.Driver) steps[steps.indexOf(step) + 1] else step, state.steps[state.page])
            assertEquals("", state.driverSource)
        }
    }
}
