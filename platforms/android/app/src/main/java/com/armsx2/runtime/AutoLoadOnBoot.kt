// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

/** Whether a game starts from its last autosave. */
object AutoLoadOnBoot : GameSwitch("autoLoadOnBoot") {
    /** Whether a game that is not identified yet may have to load its autosave: another app can start one that is not
     *  in the library, and which it is shows only once it runs. [appliesTo] then decides. */
    fun mayApply(): Boolean =
        global() || MainActivityRuntime.prefs.all.any { (key, value) -> key.startsWith(gamePrefix) && value == true }
}
