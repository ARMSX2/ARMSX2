// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.touch

import com.armsx2.EmuState
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.gameWithSerial
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** The on-screen D-pad, left stick or both (#1232): what each choice shows, and which game it is for. */
class TouchDirectionsTest {
    private val one = "SLUS-20001"
    private val two = "SLUS-20002"

    private fun TouchLayout.shows(id: TouchButtonId) = buttons.single { it.id == id }.enabled
    private fun plays(serial: String?) {
        MainActivityRuntime.currentGame.value = serial?.let(::gameWithSerial)
        MainActivityRuntime.eState.value = if (serial == null) EmuState.STOPPED else EmuState.RUNNING
        TouchControls.loadDirections()
    }

    @Before fun freshSettings() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
        plays(null)
    }

    @After fun noGame() = plays(null)

    @Test fun bothAreOnScreenUntilOneIsChosen() {
        for (layout in listOf(TouchLayout.default(), TouchLayout.defaultPortrait())) {
            val shown = TouchControls.withDirections(layout, TouchControls.directions.intValue)
            assertTrue(shown.shows(TouchButtonId.DPAD) && shown.shows(TouchButtonId.L_STICK))
        }
    }

    @Test fun oneAloneHidesOnlyTheOther() {
        val layout = TouchLayout.default()
        val dpad = TouchControls.withDirections(layout, TouchControls.DIRECTIONS_DPAD)
        assertTrue(dpad.shows(TouchButtonId.DPAD))
        assertFalse(dpad.shows(TouchButtonId.L_STICK))
        val stick = TouchControls.withDirections(layout, TouchControls.DIRECTIONS_STICK)
        assertFalse(stick.shows(TouchButtonId.DPAD))
        assertTrue(stick.shows(TouchButtonId.L_STICK))
        val two = setOf(TouchButtonId.DPAD, TouchButtonId.L_STICK)
        for (shown in listOf(dpad, stick))
            assertEquals(layout.buttons.filter { it.id !in two }, shown.buttons.filter { it.id !in two })
    }

    @Test fun theChosenOneShowsThoughTheLayoutHidesIt() {
        val hidden = TouchLayout(TouchLayout.default().buttons.map { if (it.id == TouchButtonId.DPAD) it.copy(enabled = false) else it })
        assertTrue(TouchControls.withDirections(hidden, TouchControls.DIRECTIONS_DPAD).shows(TouchButtonId.DPAD))
        assertFalse(TouchControls.withDirections(hidden, TouchControls.DIRECTIONS_LAYOUT).shows(TouchButtonId.DPAD))
    }

    @Test fun aChoiceInAGameIsThatGamesOwn() {
        plays(one)
        TouchControls.setDirections(TouchControls.DIRECTIONS_DPAD)
        assertEquals(TouchControls.DIRECTIONS_DPAD, TouchControls.directions.intValue)
        plays(two)
        assertEquals(TouchControls.DIRECTIONS_LAYOUT, TouchControls.directions.intValue)
        plays(one)
        assertEquals(TouchControls.DIRECTIONS_DPAD, TouchControls.directions.intValue)
        assertEquals(TouchControls.DIRECTIONS_LAYOUT, TouchControls.directionsFor(null))
    }

    @Test fun theChoiceForAllGamesCountsWhereAGameHasNone() {
        TouchControls.setDirectionsFor(one, TouchControls.DIRECTIONS_LAYOUT)
        TouchControls.setDirectionsFor(null, TouchControls.DIRECTIONS_STICK)
        plays(two)
        assertEquals(TouchControls.DIRECTIONS_STICK, TouchControls.directions.intValue)
        plays(one)
        assertEquals(TouchControls.DIRECTIONS_LAYOUT, TouchControls.directions.intValue)
    }

    @Test fun aChoiceForAnotherGameLeavesTheRunningOneAsItIs() {
        plays(one)
        TouchControls.setDirectionsFor(two, TouchControls.DIRECTIONS_STICK)
        assertEquals(TouchControls.DIRECTIONS_LAYOUT, TouchControls.directions.intValue)
    }

    @Test fun theBootOfAGameBringsItsChoice() {
        TouchControls.setDirectionsFor(one, TouchControls.DIRECTIONS_DPAD)
        TouchControls.applyForSerial(one)
        assertEquals(TouchControls.DIRECTIONS_DPAD, TouchControls.directions.intValue)
        TouchControls.applyForSerial(two)
        assertEquals(TouchControls.DIRECTIONS_LAYOUT, TouchControls.directions.intValue)
    }
}
