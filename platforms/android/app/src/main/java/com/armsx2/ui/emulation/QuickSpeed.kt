// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.emulation

import androidx.compose.runtime.Composable
import com.armsx2.i18n.str
import com.armsx2.runtime.AynClocks
import com.armsx2.runtime.TvMode
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.settings.CollapsibleSection
import com.armsx2.ui.settings.SegmentedRow
import com.armsx2.ui.settings.SpeedGameRows
import com.armsx2.ui.settings.ToggleRow

@Composable
internal fun QuickSpeed() {
    SpeedGameRows(InGameOverlay.settingsState) {
        if (AynClocks.supported) {
            CollapsibleSection(str("speed.deviceClocks"), initiallyExpanded = true) {
                val onTv = TvMode.active.value || TvMode.appOnTv
                val mode = if (onTv) AynClocks.tvMode.intValue else AynClocks.mode.intValue
                SegmentedRow(
                    label = if (onTv) str("speed.tvUnderclocking") else str("speed.handheldUnderclocking"),
                    options = listOf(str("underclock.off"), str("underclock.light"), str("underclock.medium"), str("underclock.strong"), str("underclock.auto")),
                    selectedIndex = mode,
                    description = if (onTv) str("underclock.tvMode.desc") else str("underclock.mode.desc"),
                ) { if (onTv) AynClocks.setTvMode(it) else AynClocks.setMode(it) }
                if (mode == AynClocks.AUTO) {
                    ToggleRow(str("underclock.notices.label"), AynClocks.notices.value, description = str("underclock.notices.desc")) {
                        AynClocks.setNotices(it)
                    }
                }
            }
        }
    }
}
