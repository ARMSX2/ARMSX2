package com.armsx2.ui.ps2

import com.armsx2.GameInfo
import com.armsx2.navigation.SettingsCategory

/**
 * What opens each of PS2 Mode's screens, set by its menus as they are composed, so any list (a
 * game's options, a settings tab's link, a route the app navigates to) can open another.
 */
internal object Ps2Open {
    var memoryCards: (GameInfo?) -> Unit = {}
    var saveStates: (String?) -> Unit = {}
    var bios: (GameInfo?) -> Unit = {}
    var patches: (GameInfo?) -> Unit = {}
    var settings: (SettingsCategory, GameInfo?) -> Unit = { _, _ -> }
    var node: (String) -> Unit = {}
}
