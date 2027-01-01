// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import android.view.Display
import com.armsx2.input.ControllerMappings
import com.armsx2.input.ControllerMappings.SysHotkey
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SecondScreenRouteTest {
    private fun route(
        swap: Boolean = true, inGame: Boolean = true, state: Int = Display.STATE_ON,
        type: Int = 1, flags: Int = 0, product: Boolean = false, id: Int = 1,
    ) = secondScreenRoute(swap, inGame, id, state, flags, type, product)

    @Test
    fun libraryAndSetupKeepThePanelWithEitherPreference() {
        assertEquals(SecondScreenRole.Panel, route(swap = false, inGame = false))
        assertEquals(SecondScreenRole.Panel, route(inGame = false))
        assertEquals(SecondScreenRole.Game, route())
        assertEquals(SecondScreenRole.Panel, route(swap = false))
    }

    @Test
    fun aConnectedScreenCanGoDarkAndComeBack() {
        assertEquals(null, route(state = Display.STATE_OFF))
        assertEquals(null, route(state = Display.STATE_DOZE))
        assertEquals(SecondScreenRole.Game, route())
    }

    @Test
    fun aVirtualDisplayCannotTakeTheGame() {
        assertEquals(null, route(type = 4))
        assertEquals(null, route(type = 5, flags = Display.FLAG_PRESENTATION))
        assertEquals(null, route(flags = Display.FLAG_PRIVATE))
        assertEquals(null, route(type = -1))
    }

    @Test
    fun acceptPhysicalScreensEvenWithoutThePresentationFlag() {
        assertEquals(SecondScreenRole.Game, route(type = 1))
        assertEquals(SecondScreenRole.Game, route(type = 2))
        assertEquals(SecondScreenRole.Game, route(type = -1, product = true))
        assertEquals(SecondScreenRole.Game, route(type = -1, id = Display.DEFAULT_DISPLAY))
    }

    @Test
    fun searchCanFindThePanelAndItsSwitch() {
        val entries = com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
        assertTrue(entries.any { it.text == "secondScreen.label" })
        assertTrue(entries.any { it.text == "secondScreen.floating" })
        assertTrue(entries.any { it.text == "secondScreen.floating.keepAspect" })
        assertTrue(entries.any { it.text == "secondScreen.swap" })
    }

    @Test
    fun screenHotkeysAreAdjacentWithoutRenumberingBindings() {
        val order = ControllerMappings.hotkeysInDisplayOrder
        assertEquals(SysHotkey.SWAP_SCREENS, order[order.indexOf(SysHotkey.SECOND_SCREEN) + 1])
        assertEquals(SysHotkey.TURBO_TOGGLE.ordinal + 1, SysHotkey.SWAP_SCREENS.ordinal)
    }

    @Test
    fun floatingOverlayStaysActiveInSplitScreenAndHidesWhenMinimizedOrNotInGame() {
        assertFalse(secondScreenActive(enabled = false, floating = true, foreground = true, visible = true, inGame = true))
        // Floating overlay only shows while a game is running/paused.
        assertFalse(secondScreenActive(enabled = true, floating = true, foreground = true, visible = true, inGame = false))
        assertTrue(secondScreenActive(enabled = true, floating = true, foreground = true, visible = true, inGame = true))
        // Physical second display still shows in the library when focused.
        assertTrue(secondScreenActive(enabled = true, floating = false, foreground = true, visible = true, inGame = false))
        // Split-screen / pop-up app focused (foreground=false, visible=true): only floating stays active in-game.
        assertFalse(secondScreenActive(enabled = true, floating = false, foreground = false, visible = true, inGame = true))
        assertTrue(secondScreenActive(enabled = true, floating = true, foreground = false, visible = true, inGame = true))
        // Minimized (foreground=false, visible=false): both modes deactivate.
        assertFalse(secondScreenActive(enabled = true, floating = true, foreground = false, visible = false, inGame = true))
    }

    @Test
    fun pauseKeepsFloatingWindowOnlyWhenVisibleAndShowing() {
        assertTrue(shouldKeepFloatingOnPause(floating = true, visible = true, floatingShowing = true))
        assertFalse(shouldKeepFloatingOnPause(floating = true, visible = false, floatingShowing = true))
        assertFalse(shouldKeepFloatingOnPause(floating = true, visible = true, floatingShowing = false))
        assertFalse(shouldKeepFloatingOnPause(floating = false, visible = true, floatingShowing = true))
    }

    @Test
    fun floatingPermissionGateWarnsOnceUntilResetOrGranted() {
        val gate = FloatingPermissionGate()
        assertTrue(gate.onMissingPermission())
        assertFalse(gate.onMissingPermission())

        gate.onPermissionGranted()
        assertTrue(gate.onMissingPermission())

        gate.reset()
        gate.markPrompted()
        assertFalse(gate.onMissingPermission())

        gate.reset()
        assertTrue(gate.onMissingPermission())
    }
}
