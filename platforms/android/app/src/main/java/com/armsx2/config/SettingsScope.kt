// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import org.json.JSONObject

/** Global holds the baseline. Game holds only the settings pinned for one title. */
enum class SettingsScope {
    Global, Game;

    /** Preferences and backups can contain keys from older versions. Keep unknown
     *  settings intact so an unrelated edit doesn't erase another version's data. */
    internal fun filterStored(input: JSONObject): JSONObject {
        if (!input.has("vsyncEnable") && (this == Game || !input.has("dynamicPacing"))) return input
        val out = JSONObject()
        for (key in input.keys()) {
            if (key == "vsyncEnable" || (this == Global && key == "dynamicPacing")) continue
            out.put(key, input.get(key))
        }
        return out
    }
}
