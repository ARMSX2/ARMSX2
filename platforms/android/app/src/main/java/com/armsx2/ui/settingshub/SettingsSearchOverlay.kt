// SPDX-License-Identifier: GPL-3.0+
package com.armsx2.ui.settingshub

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.i18n.EN
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.home.LibraryKeyboard

/**
 * Controller-native settings search. Reuses the library's on-screen keyboard (the system IME
 * can't be D-pad-driven) to type a query, shows live results, and jumps to the SPECIFIC control
 * — highlighting + scrolling to it in its tab, not just opening the tab.
 *
 * Driven from MainActivityRuntime.dispatchKeyEvent / fireNavMove while [visible]: the keyboard
 * owns input while up (A = key, X = backspace, Done/B = browse). Once it's dismissed, D-pad/stick
 * moves the result selection, A jumps, Y re-opens the keyboard, B closes. Touch works throughout.
 */
internal object SettingsSearch {
    /** [sections] holds the resolved CollapsibleSection titles that must open for the result
     *  to be visible — the chain from the search entry, resolved like [label]. */
    data class Result(
        val label: String,
        val category: SettingsCategory,
        val sections: List<String> = emptyList(),
        val focusId: String? = null,
        val achievements: Boolean = false,
        val isTopic: Boolean = false,
    )

    val visible = mutableStateOf(false)
    val query = mutableStateOf("")
    val selected = mutableIntStateOf(0)

    /** Latest filtered results, published by the overlay each recomposition for the dispatcher. */
    @Volatile
    var results: List<Result> = emptyList()
    private var onJump: (Result) -> Unit = {}

    fun open(onJump: (Result) -> Unit) {
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SELECT)
        this.onJump = onJump
        query.value = ""
        selected.intValue = 0
        results = emptyList()
        visible.value = true
        LibraryKeyboard.open("", ::setQuery, I18n.get("settings.search.placeholder"))
    }

    fun setQuery(q: String) {
        query.value = q
        selected.intValue = 0
    }

    fun move(delta: Int) {
        val n = results.size
        if (n > 0) selected.intValue = (selected.intValue + delta).coerceIn(0, n - 1)
    }

    fun activate() {
        val r = results.getOrNull(selected.intValue) ?: return
        val jump = onJump
        close()
        jump(r)
    }

    /** Re-open the keyboard to edit the query (Y from result-browse mode). */
    fun reopenKeyboard() {
        LibraryKeyboard.open(query.value, ::setQuery, I18n.get("settings.search.placeholder"))
    }

    fun close() {
        LibraryKeyboard.close()
        visible.value = false
        onJump = {}
        results = emptyList()
    }
}

@Composable
internal fun SettingsSearchOverlay(scope: BoxScope, gameSpecific: Boolean, gameMetadataAvailable: Boolean) {
    if (!SettingsSearch.visible.value) return
    val q = SettingsSearch.query.value.trim()
    I18n.current // subscribe: results relabel live on language switch
    val settings = com.armsx2.ui.InGameOverlay.settingsState.value
    val stopped = com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED
    val panelEnabled = com.armsx2.SecondScreen.enabled.value
    val results = remember(q, I18n.current, gameSpecific, gameMetadataAvailable, settings, stopped, panelEnabled,
        SettingsCategoryNav.hostSecondScreen) {
        if (q.isEmpty()) emptyList() else {
            val inputSearch = SettingsCategoryNav.hostInputSearch
            val entries = if (inputSearch == null) SETTINGS_SEARCH_INDEX + hotkeySearchEntries() else {
                SETTINGS_SEARCH_INDEX.filterNot {
                    it.category == SettingsCategory.Controls || it.category == SettingsCategory.Hotkeys || it.category == SettingsCategory.Skins
                } + if (gameSpecific) inputSearch().filter { it.gameOnly } else inputSearch()
            }
            val controls = entries.asSequence()
                .filter { !(gameSpecific && it.category == SettingsCategory.General) }
                .filter { gameSpecific || !it.gameOnly }
                .filter { !gameSpecific || gameMetadataAvailable || it.category !in listOf(SettingsCategory.Info, SettingsCategory.Patches) }
                .filter { it.available(settings, stopped) }
                .mapNotNull { e ->
                    val label = if (e.isI18nKey) I18n.get(e.text) else e.text
                    // During localization rollout an untranslated key must not appear as a search result.
                    if (e.isI18nKey && label == e.text && EN[e.text] == null) return@mapNotNull null
                    val words = buildList {
                        add(label)
                        if (e.isI18nKey) add(EN[e.text].orEmpty())
                        e.aliases.forEach { alias ->
                            add(EN[alias] ?: alias)
                            if (EN.containsKey(alias)) add(I18n.get(alias))
                        }
                    }
                    if (!matchesQuery(q, words)) return@mapNotNull null
                    val focusId = if (e.text == "secondScreen.swap" && !panelEnabled)
                        "toggle:" + I18n.get("secondScreen.label") else e.focusId
                    SettingsSearch.Result(label, e.category, e.sections.map { I18n.get(it) }, focusId)
                }
                .toList()
            val topics = settingsDestinations(gameSpecific, gameMetadataAvailable).mapNotNull { destination ->
                val key = destination.titleKey
                val label = I18n.get(key)
                if (!matchesQuery(q, listOf(label, EN[key].orEmpty()))) return@mapNotNull null
                SettingsSearch.Result(
                    label, destination.category, destination.sections.map { I18n.get(it) },
                    isTopic = true,
                )
            }
            val achievementsLabel = I18n.get("ra.title")
            val achievementResult = if (matchesQuery(q, listOf(achievementsLabel, EN["ra.title"].orEmpty(),
                    I18n.get("hub.achievementSettings"), EN["hub.achievementSettings"].orEmpty()))) {
                listOf(SettingsSearch.Result(achievementsLabel, SettingsCategory.General, achievements = true))
            } else emptyList()
            (controls + topics + achievementResult)
                .distinctBy { Triple(it.label, it.category, it.focusId) }
                .sortedWith(compareByDescending<SettingsSearch.Result> { it.label.equals(q, ignoreCase = true) }
                    .thenByDescending { it.label.startsWith(q, ignoreCase = true) }
                    .thenBy { it.label })
                .take(80)
        }
    }
    SideEffect { SettingsSearch.results = results }
    val sel = SettingsSearch.selected.intValue.coerceIn(0, (results.size - 1).coerceAtLeast(0))
    val listState = rememberLazyListState()
    LaunchedEffect(sel, results.size) {
        if (results.isNotEmpty()) runCatching { listState.animateScrollToItem(sel) }
    }

    // System back / gesture back closes the search instead of leaving the settings screen behind it.
    androidx.activity.compose.BackHandler(enabled = true) { SettingsSearch.close() }

    with(scope) {
        // Own dim so results stay readable whether or not the keyboard is up. Tapping it CLOSES
        // the search: it used to swallow taps, which with an empty query left no way out at all on
        // a touchscreen — no rows to tap and no keyboard once Done was pressed (only a controller's
        // B still worked). Reported as "click Done with nothing searched and you're stuck".
        Box(
            Modifier
                .matchParentSize()
                .background(Color.Black.copy(alpha = 0.55f))
                .clickable(
                    indication = null,
                    interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() },
                ) { SettingsSearch.close() },
        )
        Surface(
            modifier = Modifier
                .align(Alignment.TopCenter)
                .fillMaxWidth()
                .padding(top = 70.dp, start = 10.dp, end = 10.dp)
                .heightIn(max = 300.dp),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
            shadowElevation = 14.dp,
        ) {
            if (results.isEmpty()) {
                // An explicit way out, always visible. With no results there are no rows to tap,
                // so without this the panel is a dead end for touch users.
                Column(Modifier.padding(16.dp)) {
                    Text(
                        if (q.isBlank()) str("settings.search.placeholder") else str("settings.search.noResults"),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Surface(
                        onClick = { SettingsSearch.close() },
                        modifier = Modifier.padding(top = 12.dp),
                        shape = RoundedCornerShape(12.dp),
                        color = MaterialTheme.colorScheme.surfaceVariant,
                    ) {
                        Text(
                            str("action.close"),
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
                            color = MaterialTheme.colorScheme.onSurface,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }
                }
            } else {
                LazyColumn(
                    state = listState,
                    modifier = Modifier.padding(8.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    itemsIndexed(results) { i, r ->
                        SettingsSearchRow(r, selected = i == sel) {
                            SettingsSearch.selected.intValue = i
                            SettingsSearch.activate()
                        }
                    }
                }
            }
        }
    }
}

private fun matchesQuery(query: String, words: List<String>): Boolean =
    query.split(Regex("\\s+")).all { token -> words.any { it.contains(token, ignoreCase = true) } }

internal fun SettingsSearchEntry.available(settings: com.armsx2.config.Settings, stopped: Boolean): Boolean {
    if (com.armsx2.BuildConfig.LINUX) when (text) {
        "secondScreen.label" -> return SettingsCategoryNav.hostSecondScreen != null
        "backend.gpuDriver.label", "backend.glDriver.label", "renderer.orientation.label",
        "renderer.portraitPosition.label", "audio.openSles.label", "audio.recordingCompatible.label",
        "secondScreen.swap", "tvmode.label", "app.blockHome", "app.bootLogo",
        "app.launcherRotation", "app.menuSfx", "perf.adpf.label", "perf.sustainedPerformance.label" -> return false
        else -> if (category == SettingsCategory.Underclocking || text.startsWith("perf.lsfg.")) return false
    }
    val graphics = settings.graphics
    val vulkan = settings.output.renderer in listOf("auto", "vulkan")
    return when (text) {
        "underclock.mode.label", "underclock.tvMode.label", "underclock.notices.label" ->
            com.armsx2.runtime.AynClocks.supported
        "backend.gpuDriver.label", "display.depthFeedback",
        "renderer.shaderChain.preset.label" -> vulkan
        "renderer.shaderChain.scale.label", "renderer.shaderChain.params.label" -> vulkan && graphics.shaderChainEnabled && graphics.shaderChainPreset.isNotBlank()
        "backend.glDriver.label" -> settings.output.renderer == "opengl"
        "renderer.customAspect.label" -> settings.output.aspectRatio == 8 || settings.output.fmvAspectRatio == 8
        "renderer.overlayArt.opacity" -> graphics.overlayArt.isNotBlank()
        "renderer.brightness.label", "renderer.contrast.label", "renderer.saturation.label",
        "renderer.gamma.label" -> graphics.shadeBoost
        "renderer.sgsr.sharpness.label" -> graphics.upscaler in listOf(
            com.armsx2.config.Settings.UPSCALER_SGSR, com.armsx2.config.Settings.UPSCALER_SGSR_EDGE)
        "renderer.fsr1.sharpness.label" -> graphics.upscaler == com.armsx2.config.Settings.UPSCALER_FSR1
        "renderer.cas.sharpness.label" -> graphics.upscaler == com.armsx2.config.Settings.UPSCALER_OFF && graphics.casMode != 0
        "network.ethernetDevice" -> !settings.network.dev9EthEnable || settings.network.dev9EthApi != "Local Link"
        "network.addHost" -> settings.network.dev9ModeDns1 == "Internal" || settings.network.dev9ModeDns2 == "Internal"
        "audio.mic.level" -> settings.audio.micType != 0
        "audio.mic.singer2" -> settings.audio.micType == 2
        "fixes.cpuSprite.coverage" -> settings.hwFixes.cpuSpriteRenderBw != 0
        "perf.lsfg.multiplier.label", "perf.lsfg.adaptive.label",
        "perf.lsfg.fp16.label", "perf.lsfg.flowScale.label" -> graphics.lsfgEnabled
        "perf.lsfg.performance.label" -> graphics.lsfgEnabled && graphics.lsfgModel == 1
        "renderer.gsDump.label" -> !stopped
        "perf.fix.skipBios", "renderer.clearShaderCache.label", "app.bootLogo", "app.library.recents",
        "app.library.coverSize", "games.overflow.gridNames", "app.bgColor",
        "network.enableDev9VirtualHdd", "perf.sustainedPerformance.label", "perf.adpf.label" -> stopped
        else -> true
    }
}

@Composable
private fun SettingsSearchRow(r: SettingsSearch.Result, selected: Boolean, onClick: () -> Unit) {
    Surface(
        onClick = onClick,
        shape = RoundedCornerShape(12.dp),
        color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant,
        contentColor = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(Modifier.padding(horizontal = 12.dp, vertical = 9.dp)) {
            Text(
                r.label,
                fontSize = 16.sp,
                fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Text(
                if (r.achievements) str("hub.topic.network") else categoryTitle(r.category) +
                    r.sections.joinToString(separator = " › ", prefix = if (r.sections.isEmpty()) "" else " › "),
                fontSize = 12.sp,
                color = if (selected) MaterialTheme.colorScheme.onPrimary.copy(alpha = 0.85f)
                else MaterialTheme.colorScheme.primary,
            )
        }
    }
}
