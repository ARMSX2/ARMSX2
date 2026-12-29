// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.i18n

object I18n {
    private val strings = HashMap<String, String>().apply {
        put("secondScreen.gauges.waiting", "The gauges appear once you are playing.")
        put("secondScreen.gauges.paused", "PAUSED")
        put("secondScreen.gauges.tapZoom", "TAP TO ZOOM")
        put("secondScreen.gauges.holdPin", "HOLD TO PIN")
        put("secondScreen.gauges.holdClear", "HOLD TO CLEAR")
        put("secondScreen.gauges.tapUnits", "TAP FOR %s")
        put("secondScreen.gauges.dashboardShown", "GAME'S DASHBOARD SHOWN   ·   TAP TO HIDE")
        put("secondScreen.gauges.dashboardHidden", "GAME'S DASHBOARD HIDDEN   ·   TAP TO SHOW")
    }

    fun get(key: String): String = strings[key] ?: key

    fun set(key: String, value: String) {
        strings[key] = value
    }
}
