// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.EmuCoreSettings
import com.armsx2.config.Settings

/** A game fix the player switches by hand. [label] is its text's key, with the description under "[label].desc", and
 *  [field] its key in the stored settings. */
internal class ManualFix(
    val label: String,
    val field: String,
    val isOn: (EmuCoreSettings) -> Boolean,
    private val change: EmuCoreSettings.(Boolean) -> EmuCoreSettings,
) {
    /** [settings] with this fix on or off. It works whether the game database's own fixes are on or off
     *  ([EmuCoreSettings.enableGameFixes]), so that switch stays as the player set it. */
    fun set(settings: Settings, on: Boolean): Settings = settings.copy(emuCore = settings.emuCore.change(on))
}

/** Every manual fix, in the order the Fixes tab lists them. */
internal val MANUAL_FIXES = listOf(
    ManualFix("perf.fix.skipMpeg", "gamefixSkipMpeg", { it.gamefixSkipMpeg }, { copy(gamefixSkipMpeg = it) }),
    ManualFix("perf.fix.fmvSoftware", "gamefixSoftwareRendererFmv", { it.gamefixSoftwareRendererFmv }, { copy(gamefixSoftwareRendererFmv = it) }),
    ManualFix("perf.fix.eeTiming", "gamefixEETiming", { it.gamefixEETiming }, { copy(gamefixEETiming = it) }),
    ManualFix("perf.fix.instantDma", "gamefixInstantDma", { it.gamefixInstantDma }, { copy(gamefixInstantDma = it) }),
    ManualFix("perf.fix.blitFps", "gamefixBlitInternalFps", { it.gamefixBlitInternalFps }, { copy(gamefixBlitInternalFps = it) }),
    ManualFix("perf.fix.ophFlag", "gamefixOphFlag", { it.gamefixOphFlag }, { copy(gamefixOphFlag = it) }),
    ManualFix("perf.fix.gifFifo", "gamefixGifFifo", { it.gamefixGifFifo }, { copy(gamefixGifFifo = it) }),
    ManualFix("perf.fix.dmaBusy", "gamefixDmaBusy", { it.gamefixDmaBusy }, { copy(gamefixDmaBusy = it) }),
    ManualFix("perf.fix.vif1Stall", "gamefixVif1Stall", { it.gamefixVif1Stall }, { copy(gamefixVif1Stall = it) }),
    ManualFix("perf.fix.iBit", "gamefixIbit", { it.gamefixIbit }, { copy(gamefixIbit = it) }),
    ManualFix("perf.fix.fullVu0Sync", "gamefixFullVu0Sync", { it.gamefixFullVu0Sync }, { copy(gamefixFullVu0Sync = it) }),
    ManualFix("perf.fix.vuAddSub", "gamefixVuAddSub", { it.gamefixVuAddSub }, { copy(gamefixVuAddSub = it) }),
    ManualFix("perf.fix.vuOverflow", "gamefixVuOverflow", { it.gamefixVuOverflow }, { copy(gamefixVuOverflow = it) }),
    ManualFix("perf.fix.extraXgkick", "gamefixXgkick", { it.gamefixXgkick }, { copy(gamefixXgkick = it) }),
    ManualFix("perf.fix.goemonTlb", "gamefixGoemonTlb", { it.gamefixGoemonTlb }, { copy(gamefixGoemonTlb = it) }),
    ManualFix("perf.fix.vuSync", "gamefixVuSync", { it.gamefixVuSync }, { copy(gamefixVuSync = it) }),
)
