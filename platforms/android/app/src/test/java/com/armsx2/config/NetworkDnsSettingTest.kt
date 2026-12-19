// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test

class NetworkDnsSettingTest {
    @Test
    fun newSettingsUseInternalAndNoSecondary() {
        val settings = Settings()
        assertEquals("Internal", settings.network.dev9ModeDns1)
        assertEquals("None", settings.network.dev9ModeDns2)
        val keys = settings.emittedKeys()
        assertEquals("Internal", keys["DEV9/Eth/ModeDNS1"])
        assertEquals("Manual", keys["DEV9/Eth/ModeDNS2"])
        assertEquals("0.0.0.0", keys["DEV9/Eth/DNS2"])
        assertEquals("None", Settings().readFromIni(keys).network.dev9ModeDns2)
    }

    @Test
    fun explicitLegacyModesAndAddressesSurvive() {
        val legacy = JSONObject().apply {
            put("dev9ModeDns1", "Auto")
            put("dev9ModeDns2", "Manual")
            put("dev9Dns1", "1.2.3.4")
            put("dev9Dns2", "5.6.7.8")
        }
        val loaded = Settings.fromJson(legacy)
        val restored = Settings.fromJson(loaded.toJson())
        assertEquals("Auto", restored.network.dev9ModeDns1)
        assertEquals("Manual", restored.network.dev9ModeDns2)
        assertEquals("1.2.3.4", restored.network.dev9Dns1)
        assertEquals("5.6.7.8", restored.network.dev9Dns2)
        assertEquals("5.6.7.8", restored.emittedKeys()["DEV9/Eth/DNS2"])
    }

    @Test
    fun nonePreservesSavedAddressAndOverridesNativeSecondary() {
        val global = Settings().copy(network = NetworkSettings(
            dev9ModeDns1 = "Manual", dev9Dns1 = "1.2.3.4",
            dev9ModeDns2 = "Manual", dev9Dns2 = "5.6.7.8",
        ))
        val game = global.copy(network = global.network.copy(dev9ModeDns2 = "None"))
        val merged = Settings.merge(global, Settings.diff(global, game))
        assertEquals("1.2.3.4", merged.network.dev9Dns1)
        assertEquals("5.6.7.8", merged.network.dev9Dns2)
        assertEquals("None", merged.network.dev9ModeDns2)
        assertEquals("0.0.0.0", merged.emittedKeys()["DEV9/Eth/DNS2"])
        assertEquals("5.6.7.8", global.emittedKeys()["DEV9/Eth/DNS2"])
    }
}
