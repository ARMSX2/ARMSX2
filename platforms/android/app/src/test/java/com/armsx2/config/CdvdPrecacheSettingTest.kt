package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settingshub.resetCategory
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Disc precaching (EmuCore/CdvdPrecache): off unless asked for, kept across a save and load, and a
 * per-game override like any other setting.
 */
class CdvdPrecacheSettingTest {
    private val on = Settings().let { it.copy(emuCore = it.emuCore.copy(cdvdPrecache = true)) }

    @Test
    fun itIsOffByDefault() {
        assertFalse(Settings().emuCore.cdvdPrecache)
        assertFalse(Settings.fromJson(JSONObject()).emuCore.cdvdPrecache)
    }

    @Test
    fun theSettingsFileKeepsIt() {
        assertTrue(Settings.fromJson(on.toJson()).emuCore.cdvdPrecache)
        assertFalse(Settings.fromJson(Settings().toJson()).emuCore.cdvdPrecache)
    }

    @Test
    fun aGameCanTurnItOnOverTheGlobalSetting() {
        val overrides = Settings.diff(Settings(), on)
        assertEquals(true, overrides.opt("cdvdPrecache"))
        assertTrue(Settings.merge(Settings(), overrides).emuCore.cdvdPrecache)
    }

    @Test
    fun aGameThatDoesNotTouchItFollowsTheGlobalSetting() {
        assertFalse(Settings.diff(on, on).has("cdvdPrecache"))
        assertTrue(Settings.merge(on, JSONObject()).emuCore.cdvdPrecache)
    }

    @Test
    fun itIsReadBackFromTheCoresIniKey() {
        assertTrue(Settings().readFromIni(mapOf("EmuCore/CdvdPrecache" to "true")).emuCore.cdvdPrecache)
        assertFalse(on.readFromIni(mapOf("EmuCore/CdvdPrecache" to "false")).emuCore.cdvdPrecache)
        assertTrue(on.readFromIni(emptyMap()).emuCore.cdvdPrecache)
    }

    @Test
    fun theAdvancedTabsResetTurnsItOff() {
        assertFalse(on.resetCategory(SettingsCategory.Advanced).emuCore.cdvdPrecache)
    }
}
