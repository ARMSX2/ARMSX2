// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.onboarding

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The page that offers the second-screen panel: when it is there, and what moving on from it sets. */
class SetupStepsTest {
    private val withDriver = OnboardingUiState(steps = SetupStep.entries - SetupStep.SecondScreen)

    private fun OnboardingUiState.at(step: SetupStep) = copy(page = steps.indexOf(step)).also { assertEquals(step, it.step) }

    @Test
    fun thePageIsThereOnlyWithASecondDisplay() {
        val plain = OnboardingUiState()
        assertEquals(
            listOf(SetupStep.Welcome, SetupStep.Storage, SetupStep.Bios, SetupStep.Games, SetupStep.Performance, SetupStep.Ready),
            plain.withSecondDisplay(false).steps,
        )
        assertEquals(listOf(SetupStep.Performance, SetupStep.SecondScreen, SetupStep.Ready), plain.withSecondDisplay(true).steps.takeLast(3))
        assertEquals(
            listOf(SetupStep.Performance, SetupStep.Driver, SetupStep.SecondScreen, SetupStep.Ready),
            withDriver.withSecondDisplay(true).steps.takeLast(4),
        )
        assertEquals(withDriver.steps, withDriver.withSecondDisplay(true).withSecondDisplay(false).steps)
    }

    @Test
    fun aDisplayThatComesOrGoesNeverChangesThePageOnScreen() {
        for (step in withDriver.steps) {
            val with = withDriver.at(step).withSecondDisplay(true)
            assertEquals(step, with.step)
            assertTrue(SetupStep.SecondScreen in with.steps)
            assertEquals(step, with.withSecondDisplay(false).step)
        }
    }

    @Test
    fun thePageOnScreenStaysWithoutItsDisplayUntilThePlayerLeavesIt() {
        val on = withDriver.withSecondDisplay(true).at(SetupStep.SecondScreen).withSecondDisplay(false)
        assertEquals(SetupStep.SecondScreen, on.step)
        for ((by, next) in listOf(1 to SetupStep.Ready, -1 to SetupStep.Driver)) {
            val left = on.moved(by, secondDisplay = false)
            assertEquals(next, left.step)
            assertFalse(SetupStep.SecondScreen in left.steps)
        }
        // The display is back before the player leaves the page: it stays in the list.
        assertTrue(SetupStep.SecondScreen in on.moved(1, secondDisplay = true).steps)
    }

    @Test
    fun movingGoesOverThePagesThatAreThere() {
        fun walk(display: Boolean) = generateSequence(withDriver) { s -> s.moved(1, display).takeIf { it.step != s.step } }.map { it.step }.toList()
        assertEquals(withDriver.steps, walk(false))
        assertEquals(SetupStep.entries.toList(), walk(true))
        // A display that nobody announced is found when the player moves on, and one that is gone is not offered.
        assertEquals(SetupStep.SecondScreen, withDriver.at(SetupStep.Driver).moved(1, true).step)
        assertEquals(SetupStep.Ready, withDriver.withSecondDisplay(true).at(SetupStep.Driver).moved(1, false).step)
        assertEquals(SetupStep.SecondScreen, withDriver.at(SetupStep.Ready).moved(-1, true).step)
        assertEquals(0, withDriver.moved(-1, true).page)
    }

    @Test
    fun onlyMovingOnFromThePageSetsAnything() {
        val shown = withDriver.withSecondDisplay(true)
        for (step in shown.steps - SetupStep.SecondScreen) assertNull(shown.at(step).secondScreenToSet)
        assertEquals(true, shown.at(SetupStep.SecondScreen).copy(secondScreen = true).secondScreenToSet)
        assertEquals(false, shown.at(SetupStep.SecondScreen).copy(secondScreen = false).secondScreenToSet)
    }

    @Test
    fun theSwitchStartsWithThePlayersOwnChoice() {
        for (setUpBefore in listOf(false, true)) {
            assertTrue(OnboardingUiState.offeredSecondScreen(set = true, setUpBefore))
            assertFalse(OnboardingUiState.offeredSecondScreen(set = false, setUpBefore))
        }
        // Never set: on in the first setup. Later, off is what the player has lived with.
        assertTrue(OnboardingUiState.offeredSecondScreen(set = null, setUpBefore = false))
        assertFalse(OnboardingUiState.offeredSecondScreen(set = null, setUpBefore = true))
    }
}
