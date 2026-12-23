package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Test

/** When the performance display over the game is handed to the second screen and back. */
class GameOsdTest {
    private val calls = mutableListOf<String>()
    private val osd = GameOsd(hide = { calls += "hide" }, restore = { calls += "restore" })

    @Test
    fun leavingTheAppWithoutASecondScreenTouchesNothing() {
        osd.route(toPanel = false)
        osd.route(toPanel = false)

        assertEquals(emptyList<String>(), calls)
    }

    @Test
    fun aPanelThatTookTheDisplayGivesItBackOnce() {
        osd.route(toPanel = true)
        osd.route(toPanel = false)
        osd.route(toPanel = false)

        assertEquals(listOf("hide", "restore"), calls)
    }

    @Test
    fun aPanelBuiltAgainTakesItAgain() {
        osd.route(toPanel = true)
        osd.route(toPanel = false)
        osd.route(toPanel = true)
        osd.route(toPanel = true)
        osd.route(toPanel = false)

        assertEquals(listOf("hide", "restore", "hide", "hide", "restore"), calls)
    }
}
