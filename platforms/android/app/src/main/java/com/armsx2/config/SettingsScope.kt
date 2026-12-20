// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import org.json.JSONObject

/** Global holds the baseline. Game holds only the settings pinned for one title. */
enum class SettingsScope {
    Global, Game;

    /** Preferences and backups can contain keys from older versions. Keep unknown
     *  settings intact so an unrelated edit doesn't erase another version's data. */
    internal fun filterStored(stored: JSONObject): JSONObject {
        val input = withPanelSync(stored)
        if (!input.has("vsyncEnable") && (this == Game || !input.has("dynamicPacing"))) return input
        val out = JSONObject()
        for (key in input.keys()) {
            if (key == "vsyncEnable" || (this == Global && key == "dynamicPacing")) continue
            out.put(key, input.get(key))
        }
        return out
    }
}

/** Panel Sync replaced "Sync to host refresh rate". Whoever had that on keeps the panel timing off
 *  (and loses only the speed retime); the old key goes. A stored panelSync wins, so this can run on
 *  every read. */
internal fun withPanelSync(input: JSONObject): JSONObject {
    if (!input.has("syncToHostRefresh")) return input
    val out = JSONObject()
    for (key in input.keys()) if (key != "syncToHostRefresh") out.put(key, input.get(key))
    if (!out.has("panelSync")) out.put("panelSync", !input.optBoolean("syncToHostRefresh", false))
    return out
}
