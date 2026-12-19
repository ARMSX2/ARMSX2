// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.emulation

import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.ui.platform.LocalContext
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settings.IntSliderRow
import com.armsx2.ui.settings.VulkanDriverPicker
import java.io.File
import kotlin.math.roundToInt

@Composable
internal fun QuickDisplay(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val settings = state.settings
    val context = LocalContext.current
    val vulkan = settings.output.renderer in listOf("auto", "vulkan")
    DisplayHeading("pause.rendering")
    if (vulkan) VulkanDriverPicker(settings) { id ->
        viewModel.updateSettings { it.copy(output = it.output.copy(customDriverId = id)) }
    }
    if (settings.output.renderer != "software") {
        HorizontalOptions(
            title = str("renderer.upscale.label"),
            // Share the full settings-tab list so the sub-native 0.25/0.5/0.75/Native
            // options aren't dropped in the in-game quick menu.
            options = com.armsx2.ui.settings.UPSCALE_OPTIONS.map { it.value to it.label },
            selected = settings.output.upscaleFloat,
            onSelect = viewModel::setUpscale,
            field = "upscaleFloat",
            description = str("display.upscaleHint"),
        )
        // Custom internal resolution, same control as the settings tab — the quick menu only offered
        // the preset steps, so a value between them (or set per-game) could be neither seen nor
        // changed from in-game. Percentage of native: 107% is roughly true 480p height.
        com.armsx2.ui.settings.IntSliderRow(
            label = str("renderer.upscale.customScale"),
            value = (settings.output.upscaleFloat * 100f).roundToInt().coerceIn(25, 800),
            min = 25,
            max = 800,
            description = str("renderer.upscale.customScale.description"),
            valueFormatter = { "$it%" },
            onReset = { viewModel.setUpscale(1.0f) },
            onChange = { pct -> viewModel.setUpscale(pct / 100f) },
            field = "upscaleFloat",
        )
    }
    DisplayHeading("pause.picture")
    HorizontalOptions(
        title = str("renderer.displayMode.label"),
        options = listOf(
            0 to str("setup.aspect.stretch"),
            1 to str("setup.aspect.auto"),
            2 to "4:3",
            3 to "16:9",
            4 to "10:7",
            5 to "21:9",
            6 to "20:9",
            7 to "19.5:9",
            8 to str("renderer.upscale.custom"),
        ),
        selected = settings.output.aspectRatio,
        onSelect = viewModel::setAspectRatio,
        field = "aspectRatio",
    )
    if (settings.output.aspectRatio == 8) {
        IntSliderRow(
            label = str("renderer.customAspect.label"),
            value = (settings.output.customAspectRatio * 100f).roundToInt().coerceIn(50, 500),
            min = 50,
            max = 500,
            valueFormatter = { "%.2f".format(it / 100f) },
            field = "customAspectRatio",
        ) { value -> viewModel.updateSettings { it.copy(output = it.output.copy(customAspectRatio = value / 100f)) } }
    }
    HorizontalOptions(
        title = str("renderer.displayFilter.label"),
        options = listOf("Nearest", "Smooth", "Sharp").mapIndexed { index, label -> index to label },
        selected = settings.graphics.displayBilinear,
        onSelect = { value -> viewModel.updateSettings { it.copy(graphics = it.graphics.copy(displayBilinear = value)) } },
        field = "displayBilinear",
    )
    if (settings.output.renderer != "software") {
        DisplayHeading("pause.accuracy")
        HorizontalOptions(
            title = str("renderer.blendingAccuracy.label"),
            options = listOf("Minimum", "Basic", "Medium", "High", str("fixes.opt.full"), str("fixes.opt.max")).mapIndexed { index, label -> index to label },
            selected = settings.graphics.accurateBlendingUnit,
            onSelect = viewModel::setBlending,
            field = "accurateBlendingUnit",
            description = str("renderer.blendingAccuracy.description"),
        )
        HorizontalOptions(
            title = str("pause.readbacks"),
            // Index == GSHardwareDownloadMode, so the order is load-bearing. "Async" is 5 and must stay
            // last; it is experimental (non-blocking readback) and is not the default.
            options = listOf("Accurate", "Force Full", "No Readbacks", "Unsync", "Disabled", "Async")
                .mapIndexed { index, label -> index to label },
            selected = settings.graphics.hardwareDownloadMode,
            onSelect = viewModel::setHardwareDownloadMode,
            field = "hardwareDownloadMode",
            description = str("display.readbackHint"),
        )
    }
    val serial = MainActivityRuntime.currentGame.value?.serial
    val packInstalled = remember(serial) {
        serial != null && File(MainActivityRuntime.assetCopyRoot(context), "textures/$serial/replacements").list()?.isNotEmpty() == true
    }
    if (packInstalled || settings.graphics.loadTextureReplacements) TexturePackLoad(state, viewModel)
    if (vulkan) {
        com.armsx2.ui.settings.ShaderPresetControl(settings) { updated ->
            viewModel.updateSettings { it.copy(graphics = it.graphics.copy(
                shaderChainEnabled = updated.graphics.shaderChainEnabled,
                shaderChainPreset = updated.graphics.shaderChainPreset,
            )) }
        }
    }
    run {
        val get = com.armsx2.ui.common.rememberOverlayGet()
        val entries = remember(get.refresh.intValue) { get.entries() }
        if (entries.isEmpty() && settings.graphics.overlayArt.isBlank()) return@run
        HorizontalOptions(
            title = str("renderer.overlayArt.label"),
            options = listOf("" to str("renderer.overlayArt.none")) +
                entries.map { it.imagePath to it.name },
            selected = settings.graphics.overlayArt,
            onSelect = { path -> viewModel.updateSettings { it.copy(graphics = it.graphics.copy(overlayArt = path)) } },
            field = "overlayArt",
        )
        if (settings.graphics.overlayArt.isNotBlank()) {
            com.armsx2.ui.settings.IntSliderRow(
                label = str("renderer.overlayArt.opacity"),
                value = settings.graphics.overlayOpacity.coerceIn(5, 100),
                min = 5,
                max = 100,
                description = str("renderer.overlayArt.opacity.description"),
                valueFormatter = { "$it%" },
                field = "overlayOpacity",
                onReset = { viewModel.updateSettings { it.copy(graphics = it.graphics.copy(overlayOpacity = 100)) } },
                onChange = { v -> viewModel.updateSettings { it.copy(graphics = it.graphics.copy(overlayOpacity = v)) } },
            )
        }
    }
    if (vulkan && settings.graphics.lsfgDllPath.isNotBlank()) {
        com.armsx2.ui.common.LsfgEmulationCard(
            enabled = settings.graphics.lsfgEnabled,
            multiplier = settings.graphics.lsfgMultiplier,
            dllPath = settings.graphics.lsfgDllPath,
            performance = settings.graphics.lsfgPerformance,
            fp16 = settings.graphics.lsfgFp16,
            model = settings.graphics.lsfgModel,
            onModel = { m -> viewModel.updateSettings { it.copy(graphics = it.graphics.copy(lsfgModel = m)) } },
            flowScale = settings.graphics.lsfgFlowScale,
            targetRate = settings.graphics.lsfgTargetRate,
        ) { on, mult, dll, perf, flow, target, half ->
            viewModel.updateSettings {
                it.copy(
                    graphics = it.graphics.copy(
                        lsfgEnabled = on,
                        lsfgMultiplier = mult,
                        lsfgDllPath = dll,
                        lsfgPerformance = perf,
                        lsfgFp16 = half,
                        lsfgFlowScale = flow,
                        lsfgTargetRate = target,
                    ),
                )
            }
        }
    }
}

@Composable
private fun TexturePackLoad(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val settings = state.settings
    MenuSwitchRow(str("renderer.loadTexturePacks.label"), settings.graphics.loadTextureReplacements, field = "loadTextureReplacements") {
        viewModel.updateSettings { current -> current.copy(graphics = current.graphics.copy(loadTextureReplacements = it)) }
    }
}

@Composable
internal fun TexturePackControls(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val settings = state.settings
    CompactAction(str("renderer.section.texturePacks"), "▣", Modifier.fillMaxWidth(), viewModel::openTextures)
    TexturePackLoad(state, viewModel)
    if (settings.graphics.loadTextureReplacements) {
        MenuSwitchRow(str("renderer.asyncTextureLoading.label"), settings.graphics.loadTextureReplacementsAsync, field = "loadTextureReplacementsAsync") {
            viewModel.updateSettings { current -> current.copy(graphics = current.graphics.copy(loadTextureReplacementsAsync = it)) }
        }
        MenuSwitchRow(str("renderer.precacheTexturePacks.label"), settings.graphics.precacheTextureReplacements, field = "precacheTextureReplacements") {
            viewModel.updateSettings { current -> current.copy(graphics = current.graphics.copy(precacheTextureReplacements = it)) }
        }
    }
}

@Composable
internal fun CardboardControls(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val settings = state.settings
    MenuSwitchRow(str("renderer.vr.label"), settings.output.vrSideBySide, field = "vrSideBySide") {
        viewModel.updateSettings { current -> current.copy(output = current.output.copy(vrSideBySide = it)) }
    }
    if (settings.output.vrSideBySide) {
        com.armsx2.ui.settings.IntSliderRow(
            label = str("renderer.vr.size"),
            value = settings.output.vrSize,
            min = 30,
            max = 100,
            valueFormatter = { "${it}%" },
            field = "vrSize",
        ) { v -> viewModel.updateSettings { current -> current.copy(output = current.output.copy(vrSize = v)) } }
        com.armsx2.ui.settings.IntSliderRow(
            label = str("renderer.vr.distance"),
            value = settings.output.vrDistance,
            min = -100,
            max = 100,
            field = "vrDistance",
        ) { v -> viewModel.updateSettings { current -> current.copy(output = current.output.copy(vrDistance = v)) } }
        com.armsx2.ui.settings.IntSliderRow(
            label = str("renderer.vr.height"),
            value = settings.output.vrHeight,
            min = -100,
            max = 100,
            field = "vrHeight",
        ) { v -> viewModel.updateSettings { current -> current.copy(output = current.output.copy(vrHeight = v)) } }
    }
}

@Composable
private fun DisplayHeading(key: String) {
    androidx.compose.material3.Text(
        str(key),
        style = androidx.compose.material3.MaterialTheme.typography.titleSmall,
        color = androidx.compose.material3.MaterialTheme.colorScheme.primary,
    )
}
