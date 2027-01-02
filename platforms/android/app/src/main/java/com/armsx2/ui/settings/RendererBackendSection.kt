package com.armsx2.ui.settings

import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import com.armsx2.CustomDriver
import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.common.ConfirmOverlay

@Composable
fun RendererBackendSection(state: MutableState<Settings>) {
    val settings = state.value
    val rendererIds = listOf("auto", "opengl", "vulkan", "software")
    var pending by remember { mutableStateOf<String?>(null) }
    fun applyRenderer(renderer: String) {
        InGameOverlay.saveSettings(state.value.copy(output = state.value.output.copy(renderer = renderer)))
        MainActivityRuntime.renderer.value = renderer
    }
    SegmentedRow(
        label = str("backend.graphicsApi.label"),
        options = listOf(str("backend.renderer.auto"), "OpenGL", "Vulkan", str("backend.renderer.software")),
        selectedIndex = rendererIds.indexOf(settings.output.renderer).coerceAtLeast(0),
        onChange = { index ->
            val renderer = rendererIds[index]
            if (renderer != settings.output.renderer) {
                if (MainActivityRuntime.eState.value == EmuState.STOPPED) applyRenderer(renderer)
                else pending = renderer
            }
        },
        field = "renderer",
    )
    pending?.let { renderer ->
        ConfirmOverlay(
            title = str("backend.applyRestart"),
            message = str("display.restartConfirm"),
            onDismiss = { pending = null },
            onConfirm = {
                pending = null
                applyRenderer(renderer)
                MainActivityRuntime.restart()
            },
            idPrefix = "renderer.backend",
        )
    }
    if (settings.output.renderer in listOf("auto", "vulkan")) {
        SettingsDivider()
        var pendingDriver by remember { mutableStateOf<String?>(null) }
        val context = LocalContext.current
        fun applyDriver(id: String) {
            InGameOverlay.saveSettings(state.value.copy(output = state.value.output.copy(customDriverId = id)))
            // The save above only stores values that changed, so pin the game's choice explicitly.
            InGameOverlay.currentSerial.value?.takeIf { InGameOverlay.editingGame }?.let { pinGameDriver(it, id) }
        }
        com.armsx2.ui.common.DriverManagerSection(onDriverSelect = { raw ->
            val id = raw.orEmpty()
            // Compare with the driver this scope runs, not the stored value: a game that inherits
            // the global driver still has to get it as its own choice when the player picks it.
            val activeId = CustomDriver.effectiveId(
                settings.output.customDriverId,
                ConfigStore.loadGlobal().output.customDriverId,
                CustomDriver.listInstalled(context).map { it.id },
            ).orEmpty()
            if (MainActivityRuntime.eState.value == EmuState.STOPPED || id == activeId) applyDriver(id)
            else pendingDriver = id
        })
        pendingDriver?.let { id ->
            ConfirmOverlay(
                title = str("backend.applyRestart"),
                message = str("display.restartConfirm"),
                onDismiss = { pendingDriver = null },
                onConfirm = {
                    pendingDriver = null
                    applyDriver(id)
                    MainActivityRuntime.restart()
                },
                idPrefix = "renderer.driverManager",
            )
        }
    } else if (settings.output.renderer == "opengl") {
        SettingsDivider()
        var pendingAngle by remember { mutableStateOf<Boolean?>(null) }
        com.armsx2.ui.common.AngleDriverSection(settings.display.useAngleOpenGL) { on ->
            if (MainActivityRuntime.eState.value == EmuState.STOPPED)
                InGameOverlay.saveSettings(state.value.copy(display = state.value.display.copy(useAngleOpenGL = on)))
            else pendingAngle = on
        }
        pendingAngle?.let { on ->
            ConfirmOverlay(
                title = str("backend.applyRestart"),
                message = str("display.restartConfirm"),
                onDismiss = { pendingAngle = null },
                onConfirm = {
                    pendingAngle = null
                    InGameOverlay.saveSettings(state.value.copy(display = state.value.display.copy(useAngleOpenGL = on)))
                    MainActivityRuntime.restart()
                },
                idPrefix = "renderer.angle",
            )
        }
    }
}

/** Stores [id] as [serial]'s own driver, also when it matches the global one. */
private fun pinGameDriver(serial: String, id: String) {
    val overrides = ConfigStore.loadOverrides(serial) ?: org.json.JSONObject()
    overrides.put("customDriverId", id)
    ConfigStore.saveOverrides(serial, overrides)
}

@Composable
internal fun VulkanDriverPicker(settings: Settings, onChange: (String) -> Unit) {
    val context = LocalContext.current
    val installed = remember(settings.output.customDriverId) { CustomDriver.listInstalled(context) }
    val gameSerial = InGameOverlay.currentSerial.value?.takeIf { InGameOverlay.editingGame }
    val inheritId = "__inherit__"
    val ids = CustomDriver.pickerOrder(installed, inheritId.takeIf { gameSerial != null })
    val override = gameSerial?.let(ConfigStore::loadOverrides)?.has("customDriverId") == true
    val recommendation = remember { com.armsx2.GpuInfo.recommendation(com.armsx2.GpuInfo.rendererName()) }
    val recommendedLabel = recommendation?.sourceLabel ?: str("backend.driver.recommendSystem")
    val globalId = ConfigStore.loadGlobal().output.customDriverId
    val effectiveId = CustomDriver.effectiveId(settings.output.customDriverId, globalId, installed.map { it.id }).orEmpty()
    var pending by remember { mutableStateOf<String?>(null) }
    fun applyDriver(id: String) {
        if (id == inheritId && gameSerial != null) {
            onChange(globalId)
            val overrides = ConfigStore.loadOverrides(gameSerial)
            if (overrides != null) {
                overrides.remove("customDriverId")
                ConfigStore.saveOverrides(gameSerial, overrides)
            }
            InGameOverlay.settingsState.value = ConfigStore.resolveForDisplay(gameSerial)
        } else {
            onChange(id)
            if (gameSerial != null) pinGameDriver(gameSerial, id)
        }
    }
    SegmentedRow(
        label = str("backend.gpuDriver.label"),
        options = ids.map { id ->
            when (id) {
                inheritId -> str("display.useGlobalDriver")
                "" -> str("backend.driver.systemVulkan")
                else -> installed.first { it.id == id }.name
            }
        },
        selectedIndex = ids.indexOf(if (gameSerial != null && !override) inheritId else effectiveId).coerceAtLeast(0),
        description = str("display.driverRestart") + "\n" + str("backend.driver.recommended") + " " + recommendedLabel,
        field = "customDriverId",
        onChange = { index ->
            val id = ids[index]
            if (id != (if (gameSerial != null && !override) inheritId else effectiveId)) {
                if (MainActivityRuntime.eState.value == EmuState.STOPPED) applyDriver(id)
                else pending = id
            }
        },
    )
    pending?.let { id ->
        ConfirmOverlay(
            title = str("backend.applyRestart"),
            message = str("display.restartConfirm"),
            onDismiss = { pending = null },
            onConfirm = {
                pending = null
                applyDriver(id)
                MainActivityRuntime.restart()
            },
            idPrefix = "renderer.driver",
        )
    }
}

@Composable
internal fun ShaderPresetControl(
    settings: Settings,
    inlineTools: Boolean = false,
    apply: (Settings) -> Unit,
) {
    val graphics = settings.graphics
    val revision = androidx.compose.runtime.remember { androidx.compose.runtime.mutableIntStateOf(0) }
    com.armsx2.ui.common.ShaderPresetPicker(
        preset = if (graphics.shaderChainEnabled) graphics.shaderChainPreset else "",
        onPresetChange = { path ->
            apply(settings.copy(graphics = graphics.copy(
                shaderChainEnabled = path.isNotBlank(),
                shaderChainPreset = path.ifBlank { graphics.shaderChainPreset },
            )))
        },
        revision = revision.intValue,
        tools = if (inlineTools) {
            { ShaderTools(settings, apply) { revision.intValue++ } }
        } else null,
    )
}
