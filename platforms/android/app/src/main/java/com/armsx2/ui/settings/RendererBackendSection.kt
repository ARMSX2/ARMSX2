package com.armsx2.ui.settings

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.CustomDriver
import com.armsx2.config.Settings
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.common.StatusChip
import com.armsx2.ui.theme.Success
import com.armsx2.i18n.str

@Composable
fun RendererBackendSection(state: MutableState<Settings>) {
    val settings = state.value
    val rendererIds = listOf("auto", "opengl", "vulkan", "software")
    SegmentedRow(
        label = str("backend.graphicsApi.label"),
        options = listOf(str("backend.renderer.auto"), "OpenGL", "Vulkan", str("backend.renderer.software")),
        selectedIndex = rendererIds.indexOf(settings.output.renderer).coerceAtLeast(0),
        onChange = { index ->
            val renderer = rendererIds[index]
            InGameOverlay.saveSettings(settings.copy(output = settings.output.copy(renderer = renderer)))
            MainActivityRuntime.renderer.value = renderer
        },
        field = "renderer",
    )

    if (settings.output.renderer == "vulkan") {
        SettingsDivider()
        com.armsx2.ui.common.DriverManagerSection()
    } else if (settings.output.renderer == "opengl") {
        // OpenGL's "custom driver" is ANGLE — the GL analogue of the Vulkan driver list.
        SettingsDivider()
        com.armsx2.ui.common.AngleDriverSection(settings.display.useAngleOpenGL) { on ->
            InGameOverlay.saveSettings(settings.copy(display = settings.display.copy(useAngleOpenGL = on)))
        }
    }

    SettingsDivider()
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        // PS2 Mode: only while a game runs (its in-game menu). With no game running a driver or
        // renderer change is already what the next game starts with, so there is nothing to restart.
        if (MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED) {
            com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("backend.applyRestart", str("backend.applyRestart")) { MainActivityRuntime.restart() })
        }
        return
    }
    // Only while a game runs (Settings opened from its menu): with none running, a renderer or driver
    // chosen here is simply what the next game starts with, and the button would start the emulator.
    if (MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED) return
    Row(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 6.dp, vertical = 8.dp),
        horizontalArrangement = Arrangement.End,
    ) {
        OutlinedButton(onClick = MainActivityRuntime::restart, shape = RoundedCornerShape(13.dp)) {
            Text(str("backend.applyRestart"))
        }
    }
}
