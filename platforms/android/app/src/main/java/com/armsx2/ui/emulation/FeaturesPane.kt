// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.emulation

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import com.armsx2.SecondScreen
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.runtime.TvMode
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.settings.SettingsControllerNav
import com.armsx2.ui.settings.controllerFocusable

@Composable
internal fun FeaturesPane(
    state: EmulationMenuUiState,
    viewModel: EmulationMenuViewModel,
) {
    val feature = state.feature
    var last by remember { mutableIntStateOf(0) }
    val back = str("action.back")
    val focus = str(if (feature == null) PauseFeature.entries[last].titleKey else "action.back")
    LaunchedEffect(feature) {
        if (EmulationMenuInputController.inContent.value && com.armsx2.ui.common.PadInput.active.value) {
            val id = "pause.compact.$focus"
            if (!SettingsControllerNav.selectById(id)) SettingsControllerNav.focusWhenRegistered(null, id)
        }
    }
    if (feature == null) {
        PauseFeature.entries.takeWhile { it != PauseFeature.SecondScreen }.forEach { page ->
            if (page == PauseFeature.Discord && com.armsx2.ui.ps2.LocalPs2Collector.current != null) return@forEach
            CompactAction(str(page.titleKey), page.glyph, Modifier.fillMaxWidth()) {
                last = page.ordinal
                viewModel.showFeature(page)
            }
        }
        FeatureSwitches(state, viewModel)
        return
    }

    CompactAction(back, "‹", Modifier.fillMaxWidth()) { viewModel.showFeature(null) }
    when (feature) {
        PauseFeature.Textures -> TexturePackControls(state, viewModel)
        PauseFeature.Discord -> {
            com.armsx2.ui.friends.SelfChip()
            com.armsx2.ui.friends.FriendsPanel()
        }
        PauseFeature.RemotePlay -> com.armsx2.remoteplay.RemotePlayHostPanel()
        PauseFeature.Network -> com.armsx2.ui.settings.NetworkPlaySection(InGameOverlay.settingsState)
        PauseFeature.SecondScreen, PauseFeature.Tv, PauseFeature.Cardboard -> FeatureSwitches(state, viewModel)
    }
}

@Composable
private fun FeatureSwitches(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val app = LocalContext.current.applicationContext
    MenuSwitchRow(str("pause.second"), SecondScreen.enabled.value) { SecondScreen.set(app, it) }
    if (SecondScreen.enabled.value) {
        MenuSwitchRow(str("secondScreen.floating"), SecondScreen.floating.value) { SecondScreen.setFloating(app, it) }
        if (SecondScreen.floating.value) {
            MenuSwitchRow(str("secondScreen.floating.keepAspect"), SecondScreen.floatingKeepAspect.value) {
                SecondScreen.setFloatingKeepAspect(it)
            }
        } else {
            MenuSwitchRow(str("secondScreen.swap"), SecondScreen.swap.value) { SecondScreen.setSwap(app, it) }
        }
        MenuSwitchRow(str("secondScreen.moveOsd"), SecondScreen.moveOsd.value) { SecondScreen.setMoveOsd(it) }
    }
    MenuSwitchRow(str("pause.tv"), TvMode.enabled.value) { TvMode.setEnabled(it) }
    if (TvMode.active.value || TvMode.appOnTv) {
        CompactAction(str("tvmode.playHere"), "↩", Modifier.fillMaxWidth(), TvMode::playOnHandheld)
    }
    CardboardControls(state, viewModel)
}

@Composable
internal fun FastForwardSelector() {
    var speed by remember { mutableIntStateOf(MainActivityRuntime.fastForwardSpeed()) }
    val limit = MainActivityRuntime.FF_SPEED_UNLIMITED
    val label = str("perf.ffSpeed.label")
    val value = if (speed == limit) str("common.unlimited") else "${speed}×"
    fun step(delta: Int) {
        speed = when (val next = speed + delta) {
            1 -> limit
            limit + 1 -> 2
            else -> next
        }
        MainActivityRuntime.setFastForwardSpeed(speed)
    }
    Surface(
        onClick = { step(1) },
        modifier = Modifier
            .controllerFocusable("pause.ffSpeed", onConfirm = { step(1) }, onLeft = { step(-1) }, onRight = { step(1) })
            .semantics { contentDescription = "$label, $value" },
        shape = RoundedCornerShape(12.dp),
        // Plain: the row around it shows whether fast-forward is on.
        color = MaterialTheme.colorScheme.surface,
        border = androidx.compose.foundation.BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.55f)),
    ) {
        Text("‹  $value  ›", Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
            style = MaterialTheme.typography.labelLarge)
    }
}
