package com.armsx2

import com.armsx2.config.Settings
import com.armsx2.ui.InGameOverlay.OsdMode
import org.junit.Assert.assertEquals
import org.junit.Test

/** When the performance display over the game is handed to the second screen and back. */
class GameOsdTest {
    private val calls = mutableListOf<OsdMode>()
    private var selected = OsdMode.Custom
    private val osd = GameOsd({ selected }) { mode, _ -> calls += mode }

    @Test
    fun leavingTheAppWithoutASecondScreenTouchesNothing() {
        osd.route(toPanel = false)
        osd.route(toPanel = false)

        assertEquals(emptyList<OsdMode>(), calls)
    }

    @Test
    fun aPanelThatTookTheDisplayGivesItBackOnce() {
        osd.route(toPanel = true)
        osd.route(toPanel = false)
        osd.route(toPanel = false)

        assertEquals(listOf(OsdMode.Off, OsdMode.Custom), calls)
    }

    @Test
    fun aPanelBuiltAgainTakesItAgain() {
        osd.route(toPanel = true)
        osd.route(toPanel = false)
        osd.route(toPanel = true)
        osd.route(toPanel = true)
        osd.route(toPanel = false)

        assertEquals(listOf(OsdMode.Off, OsdMode.Custom, OsdMode.Off, OsdMode.Off, OsdMode.Custom), calls)
    }

    @Test
    fun changingAspectRatioAndReapplyingSettingsKeepsStatsOffTheGame() {
        val settings = Settings()
        osd.route(toPanel = true)
        for (aspect in listOf(2, 3, 2)) {
            osd.apply(settings.copy(output = settings.output.copy(aspectRatio = aspect)))
            osd.apply() // The menu reapplies the mode after committing the change.
        }
        assertEquals(List(7) { OsdMode.Off }, calls)
        osd.route(toPanel = false)
        assertEquals(OsdMode.Custom, calls.last())
    }

    @Test
    fun bootAndHotkeyChangesRestoreTheLatestChoiceOnlyWhenThePanelCloses() {
        osd.route(toPanel = true)
        for (choice in OsdMode.entries) {
            selected = choice
            osd.apply()
            assertEquals(OsdMode.Off, calls.last())
        }
        selected = OsdMode.Min
        osd.apply()
        osd.route(toPanel = false)
        assertEquals(listOf(OsdMode.Off, OsdMode.Min), calls.takeLast(2))
    }

    @Test
    fun withoutThePanelTheGameUsesTheSelectedModeAndCustomFlags() {
        val settings = Settings()
        val applied = mutableListOf<Pair<OsdMode, Settings?>>()
        val overlay = GameOsd({ selected }) { mode, custom -> applied += mode to custom }
        for (choice in OsdMode.entries) {
            selected = choice
            overlay.apply(settings)
            assertEquals(choice to settings, applied.last())
        }
    }
}
