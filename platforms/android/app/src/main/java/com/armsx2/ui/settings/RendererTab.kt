package com.armsx2.ui.settings

import android.widget.Toast
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.config.Settings
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.Colors
import com.armsx2.ui.InGameOverlay
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File
import androidx.compose.runtime.saveable.rememberSaveable
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Renderer section of the in-game settings overlay.
 *
 * Most fields write into [Settings] via [InGameOverlay.saveSettings],
 * which honors the overlay's scope toggle (Global / Game). Upscale is
 * the one outlier — it has its own dedicated `MainActivityRuntime.upscale` state that's
 * also consumed by `MainActivityRuntime.applyRendererPrefs` and the setup wizard. Upscale
 * uses a narrow native GS helper so it can visibly apply while a game is live
 * without running the full settings commit path.
 */
internal data class UpscaleOption(val value: Float, val label: String)

// Shared so the in-game quick Graphics pane (EmulationMenuScreen) shows the exact same
// scale list — including the sub-native 0.25/0.5/0.75/Native options that its old
// hardcoded list omitted.
internal val UPSCALE_OPTIONS = listOf(
    // Sub-native (issue #207) — fewer pixels = big perf win on low/mid devices,
    // at the cost of sharpness. The GS only clamps the upper bound, so these are
    // applied as-is.
    UpscaleOption(0.25f, "0.25x"),
    UpscaleOption(0.5f, "0.5x"),
    UpscaleOption(0.75f, "0.75x"),
    UpscaleOption(1.0f, "Native"),
    UpscaleOption(1.25f, "1.25x"),
    UpscaleOption(1.5f, "1.5x"),
    UpscaleOption(1.75f, "1.75x"),
    UpscaleOption(2.0f, "2x"),
    UpscaleOption(2.25f, "2.25x"),
    UpscaleOption(2.5f, "2.5x"),
    UpscaleOption(2.75f, "2.75x"),
    UpscaleOption(3.0f, "3x"),
    UpscaleOption(3.5f, "3.5x"),
    UpscaleOption(4.0f, "4x"),
    UpscaleOption(5.0f, "5x"),
    UpscaleOption(6.0f, "6x"),
    UpscaleOption(7.0f, "7x"),
    UpscaleOption(8.0f, "8x"),
)

@Composable
fun RendererTab(state: MutableState<Settings>) {
    val s = state.value
    val scroll = settingsScrollState()
    ControllerAutoScroll(scroll)

    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)

    Column(
        modifier = Modifier
            .fillMaxWidth(),
    ) {
        CollapsibleSection(str("renderer.section.displayResolution"), initiallyExpanded = true) {
            // Graphics API (OpenGL / Vulkan) + Vulkan custom-driver picker.
            // from the removed first-run setup renderer page into settings.
            RendererBackendSection(state)
            SettingsDivider()
            // Clear Shader Cache — directly under the GPU driver picker. Switching the Vulkan driver
            // is exactly when you want to wipe the on-disk shader cache so it recompiles on the new
            // one, so the control lives with the driver rather than buried lower in the tab.
            ClearShaderCacheRow()
            SettingsDivider()
            SpeedOutputRows(state)
            SettingsDivider()
            // A value that matches no preset is a CUSTOM one (set below, per-game, or from an INI).
            // It used to fall back to index 0, which displayed 0.25x while the GS ran something
            // else entirely — so the row lied about the active resolution.
            val presetIndex = UPSCALE_OPTIONS.indexOfFirst { abs(it.value - s.output.upscaleFloat) < 0.01f }
            val customIndex = UPSCALE_OPTIONS.size
            // Whether the Custom row is OPEN has to be its own state, not "the value matches no
            // preset". Picking Custom leaves the value untouched by design, so deriving it from the
            // value alone made the tap a no-op: the selection snapped straight back to the preset
            // and the slider never appeared. A value that matches no preset (per-game, or an INI)
            // still forces it open, so the row can never misreport what the GS is running.
            val customOpen = rememberSaveable { mutableStateOf(false) }
            val showCustom = customOpen.value || presetIndex < 0
            val upscaleIndex = if (showCustom) customIndex else presetIndex
            SegmentedGridRow(
                label = str("renderer.upscale.label"),
                options = UPSCALE_OPTIONS.map { it.label } + str("renderer.upscale.custom"),
                selectedIndex = upscaleIndex,
                columns = 4,
                description = str("renderer.upscale.description"),
                onChange = { index ->
                    if (index == customIndex) {
                        // Reveal the slider and keep the current value as its starting point —
                        // jumping to some arbitrary default would throw away what they had.
                        customOpen.value = true
                    } else {
                        customOpen.value = false
                        val mult = UPSCALE_OPTIONS[index].value
                        // Persist scope-aware (per-game when the overlay scope is Game);
                        // the live GS apply happens in InGameOverlay's settings delta.
                        if (abs(s.output.upscaleFloat - mult) >= 0.01f) apply(s.copy(output = s.output.copy(upscaleFloat = mult)))
                    }
                },
                field = "upscaleFloat",
            )
            // Custom resolution scale, as a PERCENTAGE of native — the Dolphin-style numeric
            // control people ask for when a preset step is too coarse. The GS multiplier is a
            // float, so e.g. 107% turns 512x448 into a true 480p-height render without paying for
            // a full 2x. Only shown on Custom, so the preset grid stays uncluttered.
            if (upscaleIndex == customIndex) {
                IntSliderRow(
                    label = str("renderer.upscale.customScale"),
                    value = (s.output.upscaleFloat * 100f).roundToInt().coerceIn(25, 800),
                    min = 25,
                    max = 800,
                    description = str("renderer.upscale.customScale.description"),
                    valueFormatter = { "$it%" },
                    onReset = { apply(s.copy(output = s.output.copy(upscaleFloat = 1.0f))) },
                    onChange = { pct -> apply(s.copy(output = s.output.copy(upscaleFloat = pct / 100f))) },
                    field = "upscaleFloat",
                )
            }
            // The option index is the core's GSTextureUpscaleMode value (0 Off, 1 2x, 2 4x), so it
            // is stored as-is, unlike the display upscaler above.
            SegmentedRow(
                label = str("renderer.textureUpscale.label"),
                options = listOf(
                    str("common.off"),
                    str("renderer.textureUpscale.raisr2x"),
                    str("renderer.textureUpscale.raisr4x"),
                ),
                selectedIndex = s.graphics.textureUpscale.coerceIn(0, 2),
                description = str("renderer.textureUpscale.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(textureUpscale = it))) },
                field = "textureUpscale",
            )
            SettingsDivider()
            ToggleRow(
                str("renderer.dumpReplaceableTextures.label"),
                s.graphics.dumpReplaceableTextures,
                description = str("renderer.dumpReplaceableTextures.description"),
                field = "dumpReplaceableTextures",
            ) {
                apply(s.copy(graphics = s.graphics.copy(dumpReplaceableTextures = it)))
            }
            SettingsDivider()
            ToggleRow(
                str("renderer.texturePackOsd.label"),
                s.graphics.osdShowTextureReplacements,
                description = str("renderer.texturePackOsd.description"),
                field = "osdShowTextureReplacements",
            ) {
                apply(s.copy(graphics = s.graphics.copy(osdShowTextureReplacements = it)))
            }
            SettingsDivider()
            SegmentedRow(
                label = str("renderer.displayMode.label"),
                // Adding an option here means widening BOTH clamps: this one and
                // EmulationMenuViewModel.setAspectRatio. A clamp left at the old maximum does not
                // fail loudly -- it silently snaps the new choice back to the previous entry.
                options = listOf("Stretch", "Auto", "4:3", "16:9", "10:7", "21:9", "20:9", "19.5:9", "Custom"),
                selectedIndex = s.output.aspectRatio.coerceIn(0, 8),
                description = str("renderer.displayMode.description"),
                onChange = { apply(s.copy(output = s.output.copy(aspectRatio = it))) },
                field = "aspectRatio",
            )
            // Only meaningful for Custom (8), so it stays hidden otherwise rather than sitting there
            // inert. Shown when EITHER the main aspect or the FMV override is Custom, since the FMV
            // path reads the same ratio.
            if (s.output.aspectRatio == 8 || s.output.fmvAspectRatio == 8) {
                IntSliderRow(
                    label = str("renderer.customAspect.label"),
                    // Presented in hundredths: the slider is integral, the setting is a float.
                    value = (s.output.customAspectRatio * 100f).toInt().coerceIn(50, 500),
                    min = 50,
                    max = 500,
                    description = str("renderer.customAspect.description"),
                    // Show the ratio itself plus its :9 equivalent, which is how phone panels are
                    // quoted — makes "I want 19.5:9" reachable without mental arithmetic.
                    valueFormatter = { hundredths ->
                        val r = hundredths / 100f
                        "%.2f  (%.1f:9)".format(r, r * 9f)
                    },
                    onChange = { apply(s.copy(output = s.output.copy(customAspectRatio = it / 100f))) },
                    field = "customAspectRatio",
                )
            }
            // Vertical Stretch: with integer scaling and a wide ratio, fills the height the
            // whole-number scale leaves, keeping the sharp scaling.
            IntSliderRow(
                label = str("renderer.stretchY.label"),
                value = s.output.stretchY.coerceIn(10, 300),
                min = 10,
                max = 300,
                description = str("renderer.stretchY.description"),
                valueFormatter = { "$it%" },
                onReset = if (s.output.stretchY != 100) { { apply(s.copy(output = s.output.copy(stretchY = 100))) } } else null,
                onChange = { apply(s.copy(output = s.output.copy(stretchY = it))) },
                field = "stretchY",
            )
            SettingsDivider()
            // FMV Aspect Ratio override — applies only during FMVs/cutscenes; "Off" keeps
            // the aspect above. Handy for games that render FMVs at a different ratio.
            SegmentedRow(
                label = str("renderer.fmvAspect.label"),
                options = listOf("Off", "Auto", "4:3", "16:9", "10:7", "21:9", "20:9", "19.5:9", "Custom"),
                selectedIndex = s.output.fmvAspectRatio.coerceIn(0, 8),
                description = str("renderer.fmvAspect.description"),
                onChange = { apply(s.copy(output = s.output.copy(fmvAspectRatio = it))) },
                field = "fmvAspectRatio",
            )
            SettingsDivider()
            // Emulation Screen Orientation — Android activity orientation, now scope-aware
            // (global ∘ per-game) like the rest of this tab. applyEmulationOrientation resolves
            // the running game's value at boot and reverts to global on exit-to-library.
            SegmentedRow(
                label = str("renderer.orientation.label"),
                options = listOf(
                    str("renderer.orientation.device"),
                    str("renderer.orientation.landscape"),
                    str("renderer.orientation.portrait"),
                    str("renderer.orientation.autoRotate"),
                ),
                selectedIndex = s.output.orientation.coerceIn(0, 3),
                description = str("renderer.orientation.description"),
                onChange = {
                    apply(s.copy(output = s.output.copy(orientation = it)))
                    MainActivityRuntime.instance?.applyEmulationOrientation()
                },
                field = "orientation",
            )
            SettingsDivider()
            // GitHub #375: where the render sits in a PORTRAIT window. Top (default) frees the
            // bottom half for touch controls; Center keeps the old vertical-centered behavior.
            // Live via NativeApp.setPortraitRenderTop (through applyTo); only affects portrait.
            SegmentedRow(
                label = str("renderer.portraitPosition.label"),
                options = listOf(str("renderer.portraitPosition.top"), str("renderer.portraitPosition.center")),
                selectedIndex = if (s.output.portraitRenderTop) 0 else 1,
                description = str("renderer.portraitPosition.description"),
                onChange = { apply(s.copy(output = s.output.copy(portraitRenderTop = it == 0))) },
                field = "portraitRenderTop",
            )
            SettingsDivider()
            // Where the render sits in a LANDSCAPE window. Center is the default; Top suits
            // foldables and clamshell controllers, whose screens open downward so a centred
            // image reads as sitting too low. Live via NativeApp.setLandscapeRenderTop.
            SegmentedRow(
                label = str("renderer.landscapePosition.label"),
                options = listOf(str("renderer.landscapePosition.center"), str("renderer.landscapePosition.top")),
                selectedIndex = if (s.output.landscapeRenderTop) 1 else 0,
                description = str("renderer.landscapePosition.description"),
                onChange = { apply(s.copy(output = s.output.copy(landscapeRenderTop = it == 1))) },
                field = "landscapeRenderTop",
            )
            SettingsDivider()
            // Side-by-side VR for phone headsets: the game drawn once in each half of the screen.
            // Live via NativeApp.setSideBySideVR (through applyTo). The sliders only move the two
            // pictures, so they show only while it is on.
            ToggleRow(
                str("renderer.vr.label"),
                s.output.vrSideBySide,
                description = str("renderer.vr.description"),
                field = "vrSideBySide",
            ) {
                apply(s.copy(output = s.output.copy(vrSideBySide = it)))
            }
            if (s.output.vrSideBySide) {
                IntSliderRow(
                    label = str("renderer.vr.size"),
                    value = s.output.vrSize,
                    min = 30,
                    max = 100,
                    description = str("renderer.vr.size.description"),
                    valueFormatter = { "${it}%" },
                    onReset = { apply(s.copy(output = s.output.copy(vrSize = 80))) },
                    field = "vrSize",
                    onChange = { apply(s.copy(output = s.output.copy(vrSize = it))) },
                )
                IntSliderRow(
                    label = str("renderer.vr.distance"),
                    value = s.output.vrDistance,
                    min = -100,
                    max = 100,
                    description = str("renderer.vr.distance.description"),
                    onReset = { apply(s.copy(output = s.output.copy(vrDistance = 0))) },
                    field = "vrDistance",
                    onChange = { apply(s.copy(output = s.output.copy(vrDistance = it))) },
                )
                IntSliderRow(
                    label = str("renderer.vr.height"),
                    value = s.output.vrHeight,
                    min = -100,
                    max = 100,
                    description = str("renderer.vr.height.description"),
                    onReset = { apply(s.copy(output = s.output.copy(vrHeight = 0))) },
                    field = "vrHeight",
                    onChange = { apply(s.copy(output = s.output.copy(vrHeight = it))) },
                )
            }
            SettingsDivider()
            // Auto Progressive Scan — holds Triangle+Cross through boot, the combo some titles
            // probe to offer 480p progressive. Takes effect on the next boot (it is a boot-time
            // pad hold, not a live setting), and only does anything on games that implement it.
            ToggleRow(
                str("renderer.autoProgressive.label"),
                s.output.autoProgressiveScan,
                description = str("renderer.autoProgressive.description"),
                field = "autoProgressiveScan",
            ) {
                apply(s.copy(output = s.output.copy(autoProgressiveScan = it)))
            }
            SettingsDivider()
            SegmentedGridRow(
                label = str("renderer.deinterlacing.label"),
                options = listOf(
                    "Auto", "Off", "Weave TFF", "Weave BFF", "Bob TFF",
                    "Bob BFF", "Blend TFF", "Blend BFF", "Adapt TFF", "Adapt BFF",
                ),
                selectedIndex = s.output.deinterlaceMode.coerceIn(0, 9),
                columns = 5,
                description = str("renderer.deinterlacing.description"),
                onChange = { apply(s.copy(output = s.output.copy(deinterlaceMode = it))) },
                field = "deinterlaceMode",
            )
        }
        SettingsDivider()
        CollapsibleSection(str("renderer.section.texturesFiltering")) {
            SegmentedRow(
                label = str("renderer.textureFiltering.label"),
                options = listOf("Nearest", "Forced", "PS2", "Sprite"),
                selectedIndex = s.graphics.textureFiltering.coerceIn(0, 3),
                description = str("renderer.textureFiltering.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(textureFiltering = it))) },
                field = "textureFiltering",
            )
            SettingsDivider()
            SegmentedRow(
                label = str("renderer.texturePreloading.label"),
                options = listOf("Off", "Partial", "Full"),
                selectedIndex = s.graphics.texturePreloading.coerceIn(0, 2),
                description = str("renderer.texturePreloading.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(texturePreloading = it))) },
                field = "texturePreloading",
            )
            SettingsDivider()
            SegmentedGridRow(
                label = str("renderer.hardwareDownloadMode.label"),
                // Index == GSHardwareDownloadMode; "Async" is 5 and must stay last. Keep this list
                // and the clamp below in sync with the enum AND with the in-game menu's copy in
                // EmulationMenuScreen — there are two independent pickers for this setting.
                options = listOf("Accurate", "Force Full", "No Readbacks", "Unsync", "Disabled", "Async"),
                selectedIndex = s.graphics.hardwareDownloadMode.coerceIn(0, 5),
                columns = 3,
                description = str("renderer.hardwareDownloadMode.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(hardwareDownloadMode = it))) },
                field = "hardwareDownloadMode",
            )
        }
        SettingsDivider()
        CollapsibleSection(str("renderer.section.displayEffects")) {
            SegmentedRow(
                label = str("renderer.displayFilter.label"),
                options = listOf("Nearest", "Smooth", "Sharp"),
                selectedIndex = s.graphics.displayBilinear.coerceIn(0, 2),
                description = str("renderer.displayFilter.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(displayBilinear = it))) },
                field = "displayBilinear",
            )
            SettingsDivider()
            SegmentedGridRow(
                label = str("renderer.tvShader.label"),
                options = listOf("Off", "Scanline", "Diagonal", "Tri", "Wave", "Lottes", "4xRGSS", "NxAGSS"),
                selectedIndex = s.graphics.tvShader.coerceIn(0, 7),
                columns = 4,
                description = str("renderer.tvShader.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(tvShader = it))) },
                field = "tvShader",
            )
            SettingsDivider()
            ToggleRow(
                str("renderer.shadeboost.label"),
                s.graphics.shadeBoost,
                description = str("renderer.shadeboost.description"),
                field = "shadeBoost",
            ) {
                apply(s.copy(graphics = s.graphics.copy(shadeBoost = it)))
            }
            if (s.graphics.shadeBoost) {
                SettingsDivider()
                IntSliderRow(
                    label = str("renderer.brightness.label"),
                    value = s.graphics.shadeBoostBrightness.coerceIn(1, 100),
                    min = 1,
                    max = 100,
                    description = str("renderer.shadeboost.fiftyIsNormal"),
                    valueFormatter = { "$it%" },
                    onChange = { apply(s.copy(graphics = s.graphics.copy(shadeBoostBrightness = it))) },
                    field = "shadeBoostBrightness",
                )
                SettingsDivider()
                IntSliderRow(
                    label = str("renderer.contrast.label"),
                    value = s.graphics.shadeBoostContrast.coerceIn(1, 100),
                    min = 1,
                    max = 100,
                    description = str("renderer.shadeboost.fiftyIsNormal"),
                    valueFormatter = { "$it%" },
                    onChange = { apply(s.copy(graphics = s.graphics.copy(shadeBoostContrast = it))) },
                    field = "shadeBoostContrast",
                )
                SettingsDivider()
                IntSliderRow(
                    label = str("renderer.saturation.label"),
                    value = s.graphics.shadeBoostSaturation.coerceIn(1, 100),
                    min = 1,
                    max = 100,
                    description = str("renderer.shadeboost.fiftyIsNormal"),
                    valueFormatter = { "$it%" },
                    onChange = { apply(s.copy(graphics = s.graphics.copy(shadeBoostSaturation = it))) },
                    field = "shadeBoostSaturation",
                )
                SettingsDivider()
                IntSliderRow(
                    label = str("renderer.gamma.label"),
                    value = s.graphics.shadeBoostGamma.coerceIn(1, 100),
                    min = 1,
                    max = 100,
                    description = str("renderer.shadeboost.fiftyIsNormal"),
                    valueFormatter = { "$it%" },
                    onChange = { apply(s.copy(graphics = s.graphics.copy(shadeBoostGamma = it))) },
                    field = "shadeBoostGamma",
                )
            }
            SettingsDivider()
            ToggleRow(
                str("renderer.fxaa.label"),
                s.graphics.fxaa,
                description = str("renderer.fxaa.description"),
                field = "fxaa",
            ) {
                apply(s.copy(graphics = s.graphics.copy(fxaa = it)))
            }
            SettingsDivider()
            // A picker rather than the on/off toggle this was: with SGSR there are three
            // mutually exclusive upscalers, and two toggles that silently turn each other off
            // is a worse way to say that than one list. The UI index is NOT the enum value --
            // MetalFX is 1 and is Apple-only, so it has no row here.
            val upscalerValues = listOf(
                Settings.UPSCALER_OFF, Settings.UPSCALER_FSR1,
                Settings.UPSCALER_SGSR, Settings.UPSCALER_SGSR_EDGE,
            )
            val sgsrOn = s.graphics.upscaler == Settings.UPSCALER_SGSR || s.graphics.upscaler == Settings.UPSCALER_SGSR_EDGE
            val upscalerOn = s.graphics.upscaler == Settings.UPSCALER_FSR1 || sgsrOn
            SegmentedRow(
                label = str("display.outputScaling"),
                options = listOf(str("common.off"), "FSR 1", "SGSR", "SGSR Edge", str("renderer.cas.sharpen"), str("renderer.cas.sharpenResize")),
                selectedIndex = if (!upscalerOn && s.graphics.casMode in 1..2) 3 + s.graphics.casMode else upscalerValues.indexOf(s.graphics.upscaler).coerceAtLeast(0),
                onChange = { index ->
                    apply(s.copy(graphics = s.graphics.copy(
                        upscaler = upscalerValues.getOrElse(index) { Settings.UPSCALER_OFF },
                        casMode = if (index >= 4) index - 3 else 0,
                    )))
                },
                field = "upscaler",
            )
            // One slider per upscaler, not one shared. They are never both on screen, and the
            // ranges genuinely differ: FSR1's RCAS is natively 0..100, SGSR's edge sharpness is
            // 0..2 with 100 as Qualcomm's default. Sharing a field would redefine an existing FSR
            // configuration the moment SGSR was picked.
            if (upscalerOn) {
                SettingsDivider()
                if (sgsrOn) {
                    IntSliderRow(
                        label = str("renderer.sgsr.sharpness.label"),
                        value = s.graphics.sgsrSharpness.coerceIn(0, 200),
                        min = 0,
                        max = 200,
                        valueFormatter = { "$it%" },
                        onChange = { apply(s.copy(graphics = s.graphics.copy(sgsrSharpness = it))) },
                        field = "sgsrSharpness",
                    )
                } else {
                    IntSliderRow(
                        label = str("renderer.fsr1.sharpness.label"),
                        value = s.graphics.fsrSharpness.coerceIn(0, 100),
                        min = 0,
                        max = 100,
                        valueFormatter = { "$it%" },
                        onChange = { apply(s.copy(graphics = s.graphics.copy(fsrSharpness = it))) },
                        field = "fsrSharpness",
                    )
                }
            }
            val fsr1On = upscalerOn
            // FSR's second pass IS RCAS, a contrast-adaptive sharpener, so the core runs one or
            // the other and never both. Showing CAS while FSR is on would offer a slider that
            // does nothing.
            if (!fsr1On) {
                if (s.graphics.casMode != 0) {
                    SettingsDivider()
                    IntSliderRow(
                        label = str("renderer.cas.sharpness.label"),
                        value = s.graphics.casSharpness.coerceIn(0, 100),
                        min = 0,
                        max = 100,
                        valueFormatter = { "$it%" },
                        onChange = { apply(s.copy(graphics = s.graphics.copy(casSharpness = it))) },
                        field = "casSharpness",
                    )
                }
            }
            SettingsDivider()
            // RetroArch (.slangp) chains run last in the post-process order (after
            // ShadeBoost/FXAA/CAS), so they close out Display Effects. Presentation-only
            // section — the tier wiring stays here in apply(), like every other row on
            // this tab, which is what gives it per-game override for free.
            // Lifted to ui/common so the in-game pause menu renders the SAME toggle +
            // picker (it passes its own save lambda). Tier wiring stays here in apply(),
            // like every other row on this tab — that's what gives it per-game override.
            if (s.output.renderer in listOf("auto", "vulkan")) {
                ShaderPresetControl(s, apply = ::apply)
                ShaderTools(s, ::apply)
            }
        }
        SettingsDivider()
        // Its OWN section, not a row at the bottom of Display Effects: buried under the whole
        // shader manager inside a collapsed section, nobody could find it.
        CollapsibleSection(str("renderer.section.overlayArt")) {
            OverlayArtSection(s) { apply(it) }
        }
        SettingsDivider()
        CollapsibleSection(str("renderer.section.blendingAdvanced")) {
            SegmentedRow(
                label = str("renderer.blendingAccuracy.label"),
                options = listOf("Min", "Basic", "Med", "High", "Full", "Max"),
                selectedIndex = s.graphics.accurateBlendingUnit.coerceIn(0, 5),
                description = str("renderer.blendingAccuracy.description"),
                onChange = { apply(s.copy(graphics = s.graphics.copy(accurateBlendingUnit = it))) },
                field = "accurateBlendingUnit",
            )
            // Blending-accuracy companion features (match upstream's grouping under
            // Blending Accuracy). ROV + Accurate Alpha Test apply live; AA1 needs a
            // game restart.
            SettingsDivider()
            if (s.output.renderer in listOf("auto", "vulkan")) ToggleRow(
                str("display.depthFeedback"),
                s.display.hwRov,
                description = str("display.depthFeedback.description"),
                field = "hwRov",
            ) {
                apply(s.copy(display = s.display.copy(hwRov = it)))
            }
            SettingsDivider()
            // Every Android GPU is a tiler, so this is aimed at us even though it landed with
            // only a desktop UI. Default OFF because it is brand new, not because it is risky.
            ToggleRow(
                str("renderer.coalesceRenderPasses.label"),
                s.display.coalesceRenderPasses,
                description = str("renderer.coalesceRenderPasses.description"),
                field = "coalesceRenderPasses",
            ) {
                apply(s.copy(display = s.display.copy(coalesceRenderPasses = it)))
            }
            SettingsDivider()
            // MediaTek Mali / Mali-G57 escape hatch: those drivers are force-excluded from
            // the fbfetch path natively, which costs a per-primitive texture barrier on a
            // GPU with no dual-source blend. Default OFF — on is a test, not a fix.
            ToggleRow(
                str("renderer.forceMaliFbFetch.label"),
                s.display.forceMaliFbFetch,
                description = str("renderer.forceMaliFbFetch.description"),
                field = "forceMaliFbFetch",
            ) {
                apply(s.copy(display = s.display.copy(forceMaliFbFetch = it)))
            }
            SettingsDivider()
            ToggleRow(
                str("renderer.hwAa1.label"),
                s.display.hwAa1,
                description = str("renderer.hwAa1.description"),
                field = "hwAa1",
            ) {
                apply(s.copy(display = s.display.copy(hwAa1 = it)))
            }
            // Hardware & upscaling compatibility fixes now live in the dedicated
            // "Fixes" tab (FixesTab) to keep Render focused on quality/display.
            SettingsDivider()
            ToggleRow(
                str("renderer.hwMipmapping.label"),
                s.graphics.hwMipmap,
                description = str("renderer.hwMipmapping.description"),
                field = "hwMipmap",
            ) {
                apply(s.copy(graphics = s.graphics.copy(hwMipmap = it)))
            }
            SettingsDivider()
            // TriFilter is signed (-1 = Auto). Map enum range onto 0..3.
            val triLabels = listOf("Auto", "Off", "PS2", "Forced")
            val triIdx = (s.hwFixes.triFilter + 1).coerceIn(0, 3)
            SegmentedRow(
                label = str("renderer.trilinear.label"),
                options = triLabels,
                selectedIndex = triIdx,
                description = str("renderer.trilinear.description"),
                onChange = { apply(s.copy(hwFixes = s.hwFixes.copy(triFilter = it - 1))) },
                field = "triFilter",
            )
            SettingsDivider()
            val anisoLabels = listOf("Off", "2x", "4x", "8x", "16x")
            val anisoVals = listOf(0, 2, 4, 8, 16)
            val anisoIdx = anisoVals.indexOf(s.hwFixes.maxAnisotropy).coerceAtLeast(0)
            SegmentedRow(
                label = str("renderer.anisotropic.label"),
                options = anisoLabels,
                selectedIndex = anisoIdx,
                description = str("renderer.anisotropic.description"),
                onChange = { apply(s.copy(hwFixes = s.hwFixes.copy(maxAnisotropy = anisoVals[it]))) },
                field = "maxAnisotropy",
            )
            SettingsDivider()
            // GPU profile override. Auto resolves at device init via
            // GpuProfileDetector::Resolve (vendor strings + Android ro.soc.*
            // hints). Mali uses ARM_shader_framebuffer_fetch over texture
            // barriers; Adreno uses the EXT fetch / generic path; PowerVR
            // (Imagination) uses EXT/PLS like Adreno but is its own tile-based
            // GPU family; Xclipse (Samsung Exynos, AMD-RDNA2) forces framebuffer
            // fetch OFF on Vulkan (its ROAA path is broken) — pick it if the auto
            // 0x144D vendor guess doesn't fire on your driver. Marginal otherwise.
            // Changing requires a renderer restart — CheckFeatures
            // runs once at device init, so we kick MainActivityRuntime.restart() the same way
            // RestartButton does.
            SegmentedRow(
                label = str("renderer.gpuProfile.label"),
                options = listOf("Auto", "Mali", "Adreno", "PowerVR", "Xclipse"),
                selectedIndex = s.hwFixes.gpuProfile.coerceIn(0, 4),
                description = str("renderer.gpuProfile.description"),
                onChange = {
                    apply(s.copy(hwFixes = s.hwFixes.copy(gpuProfile = it)))
                },
                field = "gpuProfile",
            )
            // Here rather than among the texture pack rows, where it used to sit: a GS dump is a
            // renderer bug report. The in-game menu's Session page has the one-tap version.
            SettingsDivider()
            GsDumpCaptureRow()
        }
    }
}

@Composable
private fun OverlayArtSection(s: Settings, apply: (Settings) -> Unit) {
    val get = com.armsx2.ui.common.rememberOverlayGet()
    val entries = remember(get.refresh.intValue) { get.entries() }
    val ps2 = com.armsx2.ui.ps2.LocalPs2Collector.current
    if (ps2 != null) com.armsx2.ui.common.Ps2OverlayGetItems(get, ps2)
    else OverlayGetRows(get)
    SettingsDivider()
    // "None" first so turning it off is always one tap away, even with a long pack list.
    val options = listOf(str("renderer.overlayArt.none")) + entries.map { it.name }
    val selected = entries.indexOfFirst { it.imagePath == s.graphics.overlayArt }
        .let { if (it >= 0) it + 1 else 0 }
    SegmentedGridRow(
        label = str("renderer.overlayArt.label"),
        options = options,
        selectedIndex = selected,
        columns = 2,
        description = str("renderer.overlayArt.description"),
        field = "overlayArt",
        onChange = { idx ->
            val path = if (idx == 0) "" else entries.getOrNull(idx - 1)?.imagePath.orEmpty()
            apply(s.copy(graphics = s.graphics.copy(overlayArt = path)))
        },
    )
    if (s.graphics.overlayArt.isNotBlank()) {
        SettingsDivider()
        IntSliderRow(
            label = str("renderer.overlayArt.opacity"),
            value = s.graphics.overlayOpacity.coerceIn(5, 100),
            min = 5,
            max = 100,
            description = str("renderer.overlayArt.opacity.description"),
            valueFormatter = { "$it%" },
            field = "overlayOpacity",
            onReset = { apply(s.copy(graphics = s.graphics.copy(overlayOpacity = 100))) },
            onChange = { apply(s.copy(graphics = s.graphics.copy(overlayOpacity = it))) },
        )
    }
}

/**
 * Browse libretro's overlays, import files and import a folder, as Settings rows; the quick menu's
 * Graphics page shows them too, in its Get overlays card. Importing by hand is fiddly (a .cfg is
 * useless without the image it references), so browsing libretro's own collection comes first.
 */
@Composable
internal fun OverlayGetRows(get: com.armsx2.ui.common.OverlayGet) {
    @Composable
    fun action(id: String, label: String, onClick: () -> Unit) = Box(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .controllerFocusable(id, RoundedCornerShape(16.dp), onConfirm = onClick)
            .clickable { onClick() }
            .padding(horizontal = 6.dp, vertical = 5.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
    action("renderer.overlayArt.browse", if (get.fetching.value) str("renderer.overlayArt.browsing") else str("renderer.overlayArt.browse")) { get.browse() }
    get.catalog.value.orEmpty().forEach { entry ->
        Box(
            Modifier
                .fillMaxWidth()
                .padding(start = 14.dp)
                .clip(RoundedCornerShape(12.dp))
                .controllerFocusable("renderer.overlayArt.dl.${entry.path}", RoundedCornerShape(12.dp), onConfirm = { get.download(entry) })
                .clickable { get.download(entry) }
                .padding(horizontal = 8.dp, vertical = 7.dp),
            contentAlignment = Alignment.CenterStart,
        ) {
            Text("\u2913  ${entry.name}", color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 14.sp)
        }
    }
    action("renderer.overlayArt.import", str("renderer.overlayArt.import")) { get.importFiles() }
    // Folder import: the one that works for a RetroArch .cfg, because only a tree URI can bring
    // the artwork the cfg points at along with it.
    action("renderer.overlayArt.importFolder", str("renderer.overlayArt.importFolder")) { get.importFolder() }
    if (get.status.value.isNotBlank()) {
        Text(
            get.status.value,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontSize = 13.sp,
            modifier = Modifier.padding(horizontal = 6.dp, vertical = 4.dp),
        )
    }
}

@Composable
private fun ClearShaderCacheRow() {
    val context = LocalContext.current
    val status = remember { mutableStateOf("") }
    fun activate() {
        // A running renderer holds the caches open and would write its pipelines back after
        // the files were deleted, so the clear waits until the game is shut down.
        if (MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED) {
            com.armsx2.ui.ps2.ps2Toast(context, I18n.get("renderer.clearShaderCache.stopGameFirst"), long = true)
            return
        }
        val n = clearShaderCache(File(MainActivityRuntime.assetCopyRoot(context), "cache"))
        status.value = if (n > 0)
            "Cleared $n shader-cache file${if (n == 1) "" else "s"}. Restart the game to rebuild."
        else
            I18n.get("renderer.clearShaderCache.alreadyEmpty")
        com.armsx2.ui.ps2.ps2Toast(context, status.value, long = false)
    }
    Box(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .controllerFocusable("renderer.clearShaderCache", onConfirm = ::activate)
            .clickable(onClick = ::activate)
            .padding(horizontal = 6.dp, vertical = 5.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Column {
            Text(
                str("renderer.clearShaderCache.label"),
                color = MaterialTheme.colorScheme.onSurface,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.height(2.dp))
            Text(
                status.value.ifEmpty {
                    I18n.get("renderer.clearShaderCache.description")
                },
                color = Colors.pasx2_blue,
                fontSize = 14.sp,
                fontWeight = FontWeight.Bold,
            )
        }
    }
}

/** Delete the on-disk compiled shader/pipeline caches: every renderer's files, their debug
 *  variants, the per-game shader packs (gs_packs/), the pipeline key lists of older builds, the
 *  frame-generation SPIR-V and any temporary file a killed write left behind. They rebuild on the
 *  next renderer init. Same set as the core's GSCacheFile::DeleteAll. Returns how many files were
 *  removed. */
private fun clearShaderCache(cacheDir: File): Int {
    val prefixes = listOf("vulkan_shaders", "vulkan_pipelines", "gl_programs", "lsfg_spirv")
    var removed = 0
    cacheDir.listFiles()?.forEach { f ->
        if (f.isFile && prefixes.any { f.name.startsWith(it) } && runCatching { f.delete() }.getOrDefault(false))
            removed++
    }
    for (dir in listOf("vulkan_pipeline_keys", "gs_packs")) {
        File(cacheDir, dir).walkBottomUp().forEach { f ->
            if (f.isFile) {
                if (runCatching { f.delete() }.getOrDefault(false)) removed++
            } else {
                runCatching { f.delete() }
            }
        }
    }
    return removed
}

@Composable
private fun GsDumpCaptureRow() {
    val context = LocalContext.current
    fun activate() {
        if (MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED) {
            com.armsx2.ui.ps2.ps2Toast(context, I18n.get("renderer.gsDump.startGameFirst"), long = true)
        } else {
            // The same choice as the pause menu's: keep the dump, or send it with a report.
            com.armsx2.ui.bugreport.askGsDumpChoice {
                runCatching { NativeApp.captureGsDump(1) }
                com.armsx2.ui.ps2.ps2Toast(context, I18n.get("renderer.gsDump.queued"), long = true)
            }
        }
    }
    Box(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .controllerFocusable("renderer.gsDump", onConfirm = ::activate)
            .clickable(onClick = ::activate)
            .padding(horizontal = 6.dp, vertical = 5.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Column {
            Text(
                str("renderer.gsDump.label"),
                color = MaterialTheme.colorScheme.onSurface,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.height(2.dp))
            Text(
                str("renderer.gsDump.description"),
                color = Colors.pasx2_blue,
                fontSize = 14.sp,
                fontWeight = FontWeight.Bold,
            )
        }
    }
}


/** These settings with the preset just saved at [path] as the one in use. The file holds its values: changes
 *  these settings still have for a preset of that name are dropped, or they would hide the saved ones. */
internal fun Settings.withSavedShaderPreset(path: String): Settings =
    copy(graphics = graphics.copy(shaderChainPreset = path, shaderChainParams = graphics.shaderChainParams - path))

@Composable
internal fun ShaderTools(s: Settings, apply: (Settings) -> Unit, onPacksChanged: () -> Unit = {}) {
    com.armsx2.ui.common.ShaderChainSection(
        showPresetControl = false,
        enabled = s.graphics.shaderChainEnabled,
        preset = s.graphics.shaderChainPreset,
        params = s.graphics.shaderChainParams,
        onEnabledChange = { apply(s.copy(graphics = s.graphics.copy(shaderChainEnabled = it))) },
        onPresetChange = { apply(s.copy(graphics = s.graphics.copy(shaderChainPreset = it))) },
        onPresetSaved = { apply(s.withSavedShaderPreset(it)) },
        onParamsChange = { apply(s.copy(graphics = s.graphics.copy(shaderChainParams = it))) },
        scale = s.graphics.shaderChainScale,
        onScaleChange = { apply(s.copy(graphics = s.graphics.copy(shaderChainScale = it))) },
    )
    SettingsDivider()
    com.armsx2.ui.common.ShaderManagerSection(onPacksChanged)
}
