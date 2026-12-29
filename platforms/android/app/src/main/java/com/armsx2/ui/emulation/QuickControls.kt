// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.emulation

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import com.armsx2.i18n.str
import com.armsx2.input.ControllerMappings
import com.armsx2.ui.settings.*
import com.armsx2.ui.touch.TouchControls

@Composable
internal fun QuickControls(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    SectionCard(str("pad.section.controllers")) {
        CompactAction(str("controls.mappingPreview"), "⌁", Modifier.fillMaxWidth(), viewModel::openControlsManager)
        CompactAction(str("tab.hotkeys"), "⌘", Modifier.fillMaxWidth(), viewModel::openHotkeys)
    }
    SectionCard(str("pad.rumble.label")) {
        MenuSwitchRow(str("pad.rumble.label"), state.rumbleEnabled, onCheckedChange = viewModel::setRumble)
        var strength by remember { mutableIntStateOf(ControllerMappings.hapticIntensity()) }
        IntSliderRow(
            label = str("pad.hapticStrength.label"),
            value = strength,
            min = 0,
            max = 200,
            valueFormatter = { "$it%" },
            onChange = { strength = it; ControllerMappings.setHapticIntensity(it) },
        )
    }
    SectionCard(str("pad.onScreenControls.label")) {
        val invisible = str("controls.touchInvisible")
        val mode = TouchControls.visibilityMode.intValue
        SegmentedRow(
            label = str("pad.onScreenControls.label"),
            options = listOf(str("backend.renderer.auto"), str("pad.onScreenControls.always"),
                str("setup.toggle.off"), str("pad.onScreenControls.autoHide")),
            selectedIndex = TouchControls.visibilityChoices.indexOf(TouchControls.visibilityChoice()),
            onChange = { TouchControls.chooseVisibility(TouchControls.visibilityChoices[it]) },
        )
        if (mode in 1..10) {
            IntSliderRow(
                label = str("pad.onScreenControls.autoHideAfter"),
                value = mode, min = 1, max = 10,
                valueFormatter = { "${it}s" },
                onChange = TouchControls::setVisibilityMode,
            )
        }
        SegmentedRow(
            label = str("touch.directions.label"),
            options = listOf(str("touch.directions.layout"), str("touch.directions.dpad"), str("touch.directions.stick")),
            selectedIndex = TouchControls.directions.intValue,
            onChange = TouchControls::setDirections,
        )
        CompactAction(str("pad.editTouchLayout"), "✥", Modifier.fillMaxWidth(), viewModel::editTouchControls)
        IntSliderRow(
            label = str("controls.touchOpacity"),
            value = (TouchControls.opacity.floatValue * 100).toInt(),
            min = 0, max = 100,
            valueFormatter = { if (it == 0) invisible else "$it%" },
            onChange = { TouchControls.setOpacity(it / 100f) },
        )
        MenuSwitchRow(str("pad.touchHaptics.label"), TouchControls.touchHaptics.value,
            onCheckedChange = TouchControls::setTouchHaptics)
    }
    CollapsibleSection(str("controls.aimCamera"), initiallyExpanded = false) {
        val serial = com.armsx2.runtime.MainActivityRuntime.currentGame.value?.serial?.takeIf { it.isNotBlank() }
        var refresh by remember { mutableIntStateOf(0) }
        @Suppress("UNUSED_EXPRESSION") refresh
        ToggleRow(str("pad.rightStick.invertX.label"), ControllerMappings.stickInvertXScope(false, serial)) {
            ControllerMappings.setStickInvertX(false, it, serial); refresh++
        }
        ToggleRow(str("pad.rightStick.invertY.label"), ControllerMappings.stickInvertYScope(false, serial)) {
            ControllerMappings.setStickInvertY(false, it, serial); refresh++
        }
        GyroSection(editSerial = serial)
    }
    SectionCard(str("controls.localMultiplayer")) {
        LocalMultiplayerControls()
    }
    SectionCard(str("controls.usbMicrophone")) {
        MicrophoneSection(state.settings) { updated -> viewModel.updateSettings { current ->
            current.copy(audio = updated.audio, system = updated.system)
        } }
    }
    com.armsx2.arcade.Arcade.sessionGameId.value?.let { ArcadeControlsSection(it, pickGame = false) }
}
