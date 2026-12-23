// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.touch

import com.armsx2.EmuState
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Test

/** A touch profile holds a landscape and a portrait layout: which one is shown. */
class TouchProfilesTest {
    /** The default layout with the cross button at [x]; [cross] tells which layout one is. */
    private fun layout(x: Float) =
        TouchLayout(TouchLayout.default().buttons.map { if (it.id == TouchButtonId.CROSS) it.copy(xFrac = x) else it })
    private fun cross(layout: TouchLayout) = layout.buttons.single { it.id == TouchButtonId.CROSS }.xFrac

    private val wide = 0.1f
    private val tall = 0.2f
    private val raceWide = 0.3f
    private val raceTall = 0.4f
    private val edited = 0.5f

    private fun profile(name: String, landscape: Float, portrait: Float? = null) =
        TouchProfile(name, layout(landscape), portrait?.let(::layout))

    @Before fun twoProfiles() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        MainActivityRuntime.eState.value = EmuState.STOPPED
        TouchControls.discardEdits()
        profiles(profile("Default", wide, tall), profile("Racing", raceWide, raceTall))
    }

    @After fun landscapeAgain() {
        TouchControls.portrait.value = false
    }

    private fun profiles(vararg list: TouchProfile) {
        TouchControls.profiles.clear()
        TouchControls.profiles.addAll(list)
        TouchControls.activeProfileName.value = list.first().name
    }

    private fun hold(portrait: Boolean) {
        TouchControls.portrait.value = portrait
        TouchControls.applyActiveProfileForOrientation()
    }

    private fun shown() = cross(TouchControls.activeLayout.value)

    // ---- What is shown ----

    @Test fun pickingAProfileShowsItsLayoutForTheScreen() {
        hold(portrait = true)
        TouchControls.switchProfile("Racing")
        assertEquals(raceTall, shown())
        hold(portrait = false)
        TouchControls.switchProfile("Default")
        assertEquals(wide, shown())
    }

    @Test fun deletingTheProfileInUseShowsTheNextOnesLayoutForTheScreen() {
        TouchControls.switchProfile("Racing")
        hold(portrait = true)
        TouchControls.deleteProfile("Racing")
        assertEquals("Default", TouchControls.activeProfileName.value)
        assertEquals(tall, shown())
    }

    @Test fun aGameWithoutALayoutOfItsOwnStartsWithTheDefaultProfilesForTheScreen() {
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(tall, shown())
        TouchControls.portrait.value = false
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(wide, shown())
    }

    @Test fun aGameWithAProfileOfItsOwnStartsWithThatProfilesLayoutForTheScreen() {
        MainActivityRuntime.prefs.edit().putString("touch.active.game.SLUS-20001", "Racing").apply()
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals("Racing", TouchControls.activeProfileName.value)
        assertEquals(raceTall, shown())
        TouchControls.portrait.value = false
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(raceWide, shown())
    }

    @Test fun aGamesOwnLayoutComesBeforeTheProfiles() {
        MainActivityRuntime.prefs.edit().putString("touch.layout.game.SLUS-20001", layout(edited).toJson().toString()).apply()
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(edited, shown())
    }

    @Test fun aProfileSavedBeforePortraitLayoutsShowsItsOnlyLayoutInPortrait() {
        val old = TouchProfile.fromJson(JSONObject().put("name", "Old").put("layout", layout(raceWide).toJson()))
        assertNull(old.portraitLayout)
        profiles(profile("Default", wide, tall), old)
        TouchControls.portrait.value = true
        TouchControls.switchProfile("Old")
        assertEquals(raceWide, shown())
    }
}
