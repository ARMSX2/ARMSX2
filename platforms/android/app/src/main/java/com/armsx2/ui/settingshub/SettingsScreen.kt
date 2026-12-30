package com.armsx2.ui.settingshub

import androidx.compose.foundation.background
import androidx.compose.foundation.interaction.DragInteraction
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.foundation.layout.widthIn
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.ui.unit.sp
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import com.armsx2.GameInfo
import com.armsx2.i18n.str
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.common.ArmsBackdrop
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.settings.swipeBetweenTabs
import com.armsx2.ui.settings.controllerFocusable
import com.armsx2.ui.settings.AppTab
import com.armsx2.ui.settings.AudioTab
import com.armsx2.ui.settings.FixesTab
import com.armsx2.ui.settings.HotkeysTab
import com.armsx2.ui.settings.NetworkTab
import com.armsx2.ui.settings.OverlayTab
import com.armsx2.ui.settings.PadTab
import com.armsx2.ui.settings.PerformanceTab
import com.armsx2.ui.settings.RendererTab
import com.armsx2.ui.settings.SkinsTab
import com.armsx2.ui.settings.LocalSettingsScrollState
import com.armsx2.ui.settings.LocalSettingsSearchOpenSections

private data class PendingSettingsJump(
    val category: SettingsCategory,
    val label: String,
    val sections: List<String>,
    val focusId: String? = null,
)

/**
 * Lets L1/R1 flick between settings tabs, the way the old Refresh UI did.
 *
 * The callback is registered by [SettingsScreen] while it is composed and cleared on dispose,
 * so in-game shoulder presses still reach the pad untouched. It lives here rather than in
 * Compose focus handling because a shoulder button never reaches a Composable — the overlay
 * nav in MainActivityRuntime.dispatchKeyEvent consumes gamepad keys first, which is the same
 * reason hotkey and pad-bind capture are handled there.
 */
object SettingsCategoryNav {
    // A host which handles game input itself supplies its own global bindings.
    internal var hostInputSearch: (() -> List<SettingsSearchEntry>)? = null
    var hostInputTab: (@Composable (SettingsCategory) -> Unit)? = null
    internal var hostSecondScreen by mutableStateOf<(@Composable () -> Unit)?>(null)

    /** -1 = previous tab, +1 = next. Null whenever the settings screen isn't showing. */
    @Volatile
    var cycle: ((Int) -> Unit)? = null
}

@Composable
fun SettingsScreen(
    initialCategory: SettingsCategory,
    game: GameInfo?,
    onBack: () -> Unit,
    onOpenAbout: () -> Unit = {},
    viewModel: SettingsViewModel = viewModel(),
) {
    // A disc boot can have a native serial before the library has a GameInfo. Preserve
    // that serial when All Settings opens over the game. A library entry with no serial
    // cannot own overrides; it must stay explicitly in global scope.
    val inGameHub = com.armsx2.ui.WindowImpl.inGameScreen.value != null
    val scopeContext = game ?: com.armsx2.runtime.MainActivityRuntime.currentGame.value
    val initialNativeSerial = remember(initialCategory, game?.uri) {
        if (inGameHub) {
            com.armsx2.ui.InGameOverlay.currentSerial.value?.takeIf(String::isNotBlank)
                ?: com.armsx2.ui.InGameOverlay.runningGameKey()
        } else null
    }
    val serialContext = scopeContext?.settingsKey ?: initialNativeSerial
    var scopeSerial by remember(initialCategory, game?.uri) {
        mutableStateOf(serialContext.takeIf { game != null || inGameHub })
    }
    val scopeGame = scopeContext?.takeIf { scopeSerial != null }
    val gameSpecific = scopeSerial != null
    val gameMetadataAvailable = scopeGame?.settingsKey == scopeSerial && scopeGame != null
    // Launch the game whose per-game settings are on screen (the "Play" action in the top bar).
    // Return to Home first so the settings route isn't left on the back stack behind the game.
    val playScoped: (com.armsx2.GameInfo) -> Unit = { g ->
        com.armsx2.navigation.UiNavigator.navigate(com.armsx2.navigation.AppRoute.Home)
        // Match the working library cover-tap launch: a file:// game must be passed as a
        // bare filesystem path, not "file:///…", or the native boot rejects the path and
        // kicks straight back to the library (the flash-then-library symptom). Same
        // conversion HomeViewModel.launch / HomeShortcuts use.
        val launchPath = if (g.uri.scheme == "file") g.uri.path ?: g.uri.toString() else g.uri.toString()
        com.armsx2.runtime.MainActivityRuntime.launchGame(launchPath, g)
    }
    var showReset by remember { mutableStateOf(false) }
    var pendingJump by remember { mutableStateOf<PendingSettingsJump?>(null) }
    val screenScroll = rememberScrollState()
    val ui = viewModel.uiState.value
    val sections = remember(gameSpecific, gameMetadataAvailable) {
        settingsSections(gameSpecific, gameMetadataAvailable)
    }
    // Underclocking is reachable from search without occupying a tab.
    val displayedCategory = if (ui.category == SettingsCategory.Underclocking || sections.any { it.category == ui.category }) ui.category
        else if (gameSpecific) SettingsCategory.Performance else SettingsCategory.General
    var loaded by remember(initialCategory, game?.uri) { mutableStateOf(false) }
    val contentReady = loaded && ui.serial == scopeSerial && ui.game?.uri == scopeGame?.uri
    LaunchedEffect(initialCategory, game?.uri) {
        viewModel.load(initialCategory, scopeGame, scopeSerial)
        loaded = true
    }
    val navLayer = remember { "settings.hub.${java.util.UUID.randomUUID()}" }
    val settingsNav = com.armsx2.ui.settings.SettingsControllerNav
    DisposableEffect(navLayer) {
        settingsNav.pushLayer(navLayer)
        onDispose { settingsNav.popLayer(navLayer) }
    }

    val narrowHeader = LocalConfiguration.current.screenWidthDp < 520
    fun changeScope(nextSerial: String?) {
        if (nextSerial != scopeSerial) {
            scopeSerial = nextSerial
            pendingJump = null
            showReset = false
            val nextGame = scopeContext?.takeIf { nextSerial != null }
            val next = when {
                nextSerial == null && displayedCategory == SettingsCategory.Info -> SettingsCategory.General
                nextSerial != null && displayedCategory == SettingsCategory.Hotkeys && SettingsCategoryNav.hostInputTab != null -> SettingsCategory.Controls
                nextSerial != null && nextGame?.settingsKey != nextSerial &&
                    displayedCategory in listOf(SettingsCategory.Info, SettingsCategory.Patches) ->
                    SettingsCategory.Performance
                else -> displayedCategory
            }
            viewModel.load(next, nextGame, nextSerial)
        }
    }

    fun openCategory(category: SettingsCategory, label: String?, sections: List<String>, focusId: String? = null) {
        viewModel.selectCategory(category)
        pendingJump = PendingSettingsJump(category, label.orEmpty(), sections, focusId)
    }
    val openAchievements: () -> Unit = {
        if (com.armsx2.ui.WindowImpl.inGameScreen.value != null) {
            com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Achievements)
        } else {
            com.armsx2.navigation.UiNavigator.navigate(com.armsx2.navigation.AppRoute.Achievements)
        }
    }
    val openSearch: () -> Unit = {
        SettingsSearch.open { result ->
            if (result.achievements) openAchievements()
            else openCategory(
                result.category,
                if (result.isTopic) result.sections.lastOrNull() else result.label,
                result.sections,
                result.focusId,
            )
        }
    }
    LaunchedEffect(displayedCategory, contentReady, pendingJump) {
        if (!contentReady) return@LaunchedEffect
        val fallbackId = if (displayedCategory == SettingsCategory.Underclocking) "settings.action.search"
            else "settings.chip.$displayedCategory"
        val jump = pendingJump ?: return@LaunchedEffect
        if (displayedCategory != jump.category) return@LaunchedEffect
        screenScroll.scrollTo(0)
        val nav = com.armsx2.ui.settings.SettingsControllerNav
        if (jump.label.isNotBlank() || jump.focusId != null) {
            repeat(40) {
                val selected = jump.focusId?.let(nav::selectById) == true ||
                    (jump.label.isNotBlank() && nav.selectByLabel(jump.label))
                if (selected) {
                    pendingJump = null
                    return@LaunchedEffect
                }
                kotlinx.coroutines.delay(25)
            }
            // Some controls are conditional on a preceding choice. Bring the containing section
            // into view when that choice currently hides the row.
            if (jump.sections.isEmpty() || !nav.selectByLabel(jump.sections.last())) {
                nav.selectById(fallbackId)
            }
        } else {
            nav.selectById(fallbackId)
        }
        pendingJump = null
    }
    DisposableEffect(displayedCategory, sections) {
        SettingsCategoryNav.cycle = { direction ->
            if (!SettingsSearch.visible.value && !showReset) {
                val current = sections.indexOfFirst { it.category == displayedCategory }
                val next = if (current < 0) {
                    if (direction > 0) sections.first() else sections.last()
                } else sections[(current + direction + sections.size) % sections.size]
                openCategory(next.category, null, emptyList())
            }
        }
        onDispose { SettingsCategoryNav.cycle = null }
    }
    DisposableEffect(Unit) {
        onDispose { if (SettingsSearch.visible.value) SettingsSearch.close() }
    }

    ArmsBackdrop {
        CompositionLocalProvider(
            com.armsx2.ui.settings.LocalNavLayer provides navLayer,
            LocalSettingsScrollState provides screenScroll,
        ) {
            Column(
                Modifier
                    .fillMaxSize()
                    // Swipe sideways for the next or previous section, as the shoulder buttons do.
                    .swipeBetweenTabs { SettingsCategoryNav.cycle?.invoke(it) }
                    .verticalScroll(screenScroll)
                    .padding(bottom = 8.dp),
            ) {
                ArmsTopBar(
                    // The game being edited, so its settings are not mistaken for everyone's.
                    title = scopeSerial?.let { scopeGame?.title?.takeIf(String::isNotBlank) ?: it }
                        ?: str("hub.title"),
                    leading = {
                        // Registered in the settings nav so a controller reaches it (up from the chips).
                        Box(Modifier.controllerFocusable("settings.action.back", CircleShape, onConfirm = onBack)) {
                            RoundAction("←", str("action.back"), onBack)
                        }
                    },
                    actions = {
                        if (serialContext != null && !narrowHeader) {
                            ScopeButtons(serialContext, scopeSerial, ::changeScope)
                        }
                        // Top-bar actions registered in the settings nav so a controller can reach them
                        // (D-pad up from the category chips, then left/right across the bar), not just touch.
                        // Play: only in per-game scope — launches the game these settings belong to.
                        scopeGame?.takeIf { com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED }?.let { g ->
                            Box(Modifier.controllerFocusable("settings.action.play", CircleShape, onConfirm = { playScoped(g) })) {
                                RoundAction(
                                    "▶", str("action.play"), { playScoped(g) },
                                    glyphColor = androidx.compose.ui.graphics.Color(0xFF3DDC84),
                                )
                            }
                        }
                        // Only offer Reset where there is something to reset. Controls owns no
                        // Settings fields (its state lives in ControllerMappings) but IS
                        // resettable via resetAllControls — it was previously excluded here AND
                        // its own resetTunables had no call site, so controls had no working
                        // reset at all. Hotkeys/Skins still have none of their own.
                        if (contentReady &&
                            (categoryHasResettableSettings(displayedCategory) ||
                                (displayedCategory == SettingsCategory.Controls && SettingsCategoryNav.hostInputTab == null))) {
                            Box(Modifier.controllerFocusable("settings.action.reset", CircleShape, onConfirm = { showReset = true })) {
                                RoundAction("↺", str("action.reset"), { showReset = true })
                            }
                        }
                    },
                )
                if (serialContext != null && narrowHeader) {
                    Row(
                        Modifier.fillMaxWidth().padding(horizontal = 12.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End),
                    ) {
                        ScopeButtons(serialContext, scopeSerial, ::changeScope)
                    }
                }
                SettingsSearchButton(openSearch)
                if (game != null && serialContext == null) {
                    Text(str("hub.noGameSerial"), Modifier.padding(horizontal = 16.dp))
                }
                if (contentReady) {
                    SettingsCategoryBar(displayedCategory, sections) { category ->
                        openCategory(category, null, emptyList())
                    }
                    Spacer(Modifier.height(10.dp))
                    CompositionLocalProvider(
                        LocalSettingsSearchOpenSections provides (
                            pendingJump?.takeIf { it.category == displayedCategory }?.sections?.toSet()
                                ?: emptySet()
                        ),
                    ) {
                        androidx.compose.runtime.key(displayedCategory, scopeSerial) {
                            SettingsPanel(displayedCategory, viewModel, Modifier.fillMaxWidth())
                        }
                    }
                    Spacer(Modifier.height(16.dp))
                }
            }
        }
        // Jump-to-top for long pages — a game's giant cheat list especially. Floats over the
        // content once you're well down the page and taps smooth-scroll home. Touch affordance;
        // controller users already get the chip-row snap-to-top + D-pad scrolling.
        SettingsScrollTopButton(screenScroll)
        // Controller-native search overlay (own keyboard + result nav); inside ArmsBackdrop's
        // BoxScope so its keyboard can dock to the bottom edge over everything.
        SettingsSearchOverlay(this, gameSpecific, gameMetadataAvailable)
    }

    if (showReset) {
        // ConfirmOverlay, not AlertDialog: a Compose dialog is its own window and swallows
        // controller keys, so the old prompt could only be answered by touch.
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("action.reset"),
            // Name the TAB being reset. The old dialog said only "Global"/"Game", so users
            // reasonably assumed Reset applied to the page they were on — and it didn't.
            message = (if (!gameSpecific) str("hub.reset.global") else str("hub.reset.game"))
                .format(categoryTitle(displayedCategory)),
            confirmLabel = str("action.reset"),
            destructive = true,
            idPrefix = "settings-reset",
            onConfirm = {
                if (displayedCategory == SettingsCategory.Controls) {
                    // Controls lives in ControllerMappings, outside the Settings object, so it
                    // resets through its own path. Per-game scope drops that game's overrides.
                    com.armsx2.input.ControllerMappings.resetAllControls(scopeSerial)
                } else {
                    viewModel.resetCurrentScope(displayedCategory)
                }
                showReset = false
            },
            onDismiss = { showReset = false },
        )
    }
}

/** Floating "back to top" affordance for long settings pages — a game's giant cheat list is the
 *  worst case. Reads the scroll position through a derivedStateOf so only THIS button recomposes
 *  as you scroll (never the already-heavy page below it), and only appears once you're a good way
 *  down. Touch-only by design: controller users reach the top via the chip-row snap + D-pad. */
@Composable
private fun BoxScope.SettingsScrollTopButton(scroll: ScrollState) {
    val scope = rememberCoroutineScope()
    // Search and controller navigation bring the selected row to the bottom edge.
    // Keep its switch clear until the user scrolls by touch.
    val selected = com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId()
    var allowButton by remember(scroll, selected) { mutableStateOf(selected == null) }
    LaunchedEffect(scroll, selected) {
        if (!allowButton) {
            scroll.interactionSource.interactions.first { it is DragInteraction.Start }
            allowButton = true
        }
    }
    // ~1.5 screenfuls down before it shows, so short pages never get a floating button.
    val show by remember { derivedStateOf { scroll.value > 1500 } }
    if (show && allowButton) {
        Box(Modifier.align(Alignment.BottomEnd).padding(end = 18.dp, bottom = 22.dp)) {
            RoundAction(
                glyph = "↑",
                description = str("action.scrollTop"),
                onClick = { scope.launch { scroll.animateScrollTo(0) } },
                buttonSize = 52.dp,
            )
        }
    }
}

@Composable
private fun SettingsPanel(
    category: SettingsCategory,
    viewModel: SettingsViewModel,
    modifier: Modifier,
) {
    GlassPanel(modifier = modifier.padding(horizontal = 8.dp), contentPadding = 16.dp) {
        Column(Modifier.fillMaxWidth().background(MaterialTheme.colorScheme.surface)) {
            SectionTitle(categoryTitle(category))
            Spacer(Modifier.height(12.dp))
            // Only the tabs that own game settings have rows that take a mark.
            if (categoryHasResettableSettings(category)) {
                com.armsx2.ui.settings.OverrideLegend()
                Spacer(Modifier.height(8.dp))
            }
            Box(Modifier.fillMaxWidth()) {
                CategoryContent(category, viewModel)
            }
        }
    }
}

@Composable
private fun ScopeButtons(serial: String, selectedSerial: String?, onScope: (String?) -> Unit) {
    for (target in listOf(null, serial)) {
        val key = if (target == null) "scope.global" else "scope.game"
        val select = {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SELECT)
            onScope(target)
        }
        com.armsx2.ui.settings.ChoiceChip(
            str(key), selectedSerial == target, "settings.$key",
            Modifier.widthIn(max = 110.dp).height(44.dp), onClick = select,
        )
    }
}

@Composable
private fun SettingsSearchButton(openSearch: () -> Unit) {
    val searchShape = RoundedCornerShape(16.dp)
    Surface(
        onClick = openSearch,
        modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp)
            .controllerFocusable("settings.action.search", searchShape, onConfirm = openSearch),
        shape = searchShape,
        color = MaterialTheme.colorScheme.primaryContainer,
        contentColor = MaterialTheme.colorScheme.onPrimaryContainer,
    ) {
        Text(
            "🔍  " + str("settings.search.placeholder"),
            style = MaterialTheme.typography.titleMedium,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 13.dp),
        )
    }
}

@Composable
private fun SettingsCategoryBar(
    selected: SettingsCategory,
    sections: List<SettingsSection>,
    onSelect: (SettingsCategory) -> Unit,
) {
    // Compose every tab so the controller can focus chips outside the viewport.
    Box(Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier.horizontalScroll(rememberScrollState()).padding(vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            // Edge spacing belongs to the scrollable CONTENT, not its viewport. This
            // lets the final chip scroll fully into view before the trailing inset.
            Spacer(Modifier.size(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                sections.forEach { section ->
                    androidx.compose.runtime.key(section.category) {
                        val active = section.category == selected
                        // Keep the SELECTED chip on-screen. controllerFocusable's bringIntoView
                        // fires on FOCUS, but L1/R1 changes the selection without moving focus —
                        // so past roughly Network the active tab scrolled off the right edge and
                        // you were flicking blind. Requesting it whenever selection lands here
                        // covers both the shoulder path and a touch tap.
                        val bringIntoView = remember { BringIntoViewRequester() }
                        LaunchedEffect(active) {
                            if (active) runCatching { bringIntoView.bringIntoView() }
                        }
                        FilterChip(
                            modifier = Modifier.height(36.dp)
                                .bringIntoViewRequester(bringIntoView)
                                .controllerFocusable(
                                    "settings.chip.${section.category.name}",
                                    RoundedCornerShape(11.dp),
                                    onConfirm = { onSelect(section.category) },
                                ),
                            selected = active,
                            onClick = { onSelect(section.category) },
                            label = { Text(str(section.titleKey), maxLines = 1, style = MaterialTheme.typography.labelLarge) },
                            leadingIcon = {
                                Box(Modifier.size(17.dp), contentAlignment = Alignment.Center) {
                                    Text(
                                        section.glyph,
                                        fontSize = 13.sp,
                                        color = if (active) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            },
                            shape = RoundedCornerShape(11.dp),
                            colors = FilterChipDefaults.filterChipColors(
                                containerColor = Color.Transparent,
                                labelColor = MaterialTheme.colorScheme.onSurfaceVariant,
                                iconColor = MaterialTheme.colorScheme.primary,
                                selectedContainerColor = MaterialTheme.colorScheme.primaryContainer,
                                selectedLabelColor = MaterialTheme.colorScheme.onPrimaryContainer,
                                selectedLeadingIconColor = MaterialTheme.colorScheme.onPrimaryContainer,
                            ),
                        )
                    }
                }
            }
            Spacer(Modifier.size(8.dp))
        }
    }
}

private data class SettingsSection(val category: SettingsCategory, val titleKey: String, val glyph: String)

private fun settingsSections(gameSpecific: Boolean, gameMetadataAvailable: Boolean) = listOf(
    SettingsSection(SettingsCategory.General, "tab.app", "⌂"),
    SettingsSection(SettingsCategory.Info, "tab.info", "ⓘ"),
    SettingsSection(SettingsCategory.Performance, "tab.performance", "↯"),
    SettingsSection(SettingsCategory.Graphics, "tab.renderer", "◫"),
    SettingsSection(SettingsCategory.Audio, "tab.audio", "♫"),
    SettingsSection(SettingsCategory.Controls, "tab.controls", "⌁"),
    SettingsSection(SettingsCategory.Hotkeys, "tab.hotkeys", "⌘"),
    // Skins sits with the control-related tabs rather than after On-Screen: it is controller
    // artwork, so people look for it next to Controls and Shortcuts. Requested by Isshin.
    SettingsSection(SettingsCategory.Skins, "tab.skins", "◈"),
    SettingsSection(SettingsCategory.Network, "tab.network", "◎"),
    SettingsSection(SettingsCategory.OnScreen, "tab.overlay", "⊕"),
    SettingsSection(SettingsCategory.Advanced, "tab.fixes", "⌘"),
    SettingsSection(SettingsCategory.Patches, "tab.patches", "✦"),
).filterNot {
    (gameSpecific && it.category == SettingsCategory.General) ||
        (!gameSpecific && it.category == SettingsCategory.Info) ||
        (gameSpecific && !gameMetadataAvailable && it.category in listOf(SettingsCategory.Info, SettingsCategory.Patches)) ||
        // On Linux the core reads the controllers itself, by the bindings in its own settings.
        (com.armsx2.BuildConfig.LINUX && (it.category == SettingsCategory.Skins ||
            (gameSpecific && it.category == SettingsCategory.Hotkeys) ||
            (SettingsCategoryNav.hostInputTab == null &&
                it.category in listOf(SettingsCategory.Controls, SettingsCategory.Hotkeys))))
}

@Composable
private fun CategoryContent(category: SettingsCategory, viewModel: SettingsViewModel) {
    val inputTab = SettingsCategoryNav.hostInputTab
    if (inputTab != null && (category == SettingsCategory.Controls || category == SettingsCategory.Hotkeys)) {
        inputTab(category)
        return
    }
    when (category) {
        SettingsCategory.General -> AppTab()
        SettingsCategory.Info -> com.armsx2.ui.settings.InfoTab(viewModel.uiState.value.game)
        SettingsCategory.Performance -> PerformanceTab(viewModel.settings)
        SettingsCategory.Underclocking -> com.armsx2.ui.underclock.UnderclockingTab()
        SettingsCategory.Graphics -> RendererTab(viewModel.settings)
        SettingsCategory.Audio -> AudioTab(viewModel.settings)
        SettingsCategory.Controls -> PadTab(viewModel.settings)
        SettingsCategory.Hotkeys -> HotkeysTab(viewModel.settings)
        SettingsCategory.Network -> NetworkTab(viewModel.settings)
        SettingsCategory.OnScreen -> OverlayTab(viewModel.settings)
        SettingsCategory.Skins -> SkinsTab(viewModel.settings)
        SettingsCategory.Advanced -> FixesTab(viewModel.settings)
        SettingsCategory.Patches -> com.armsx2.ui.patches.PatchesSettingsTab(viewModel.uiState.value.game)
        SettingsCategory.About -> Unit
    }
}

@Composable
internal fun categoryTitle(category: SettingsCategory): String = when (category) {
    SettingsCategory.General -> str("tab.app")
    SettingsCategory.Info -> str("tab.info")
    SettingsCategory.Performance -> str("tab.performance")
    SettingsCategory.Underclocking -> str("underclock.title")
    SettingsCategory.Graphics -> str("tab.renderer")
    SettingsCategory.Audio -> str("tab.audio")
    SettingsCategory.Controls -> str("tab.controls")
    SettingsCategory.Hotkeys -> str("tab.hotkeys")
    SettingsCategory.Network -> str("tab.network")
    SettingsCategory.OnScreen -> str("tab.overlay")
    SettingsCategory.Skins -> str("tab.skins")
    SettingsCategory.Advanced -> str("tab.fixes")
    SettingsCategory.Patches -> str("patches.dialog.patchesAndCheats")
    SettingsCategory.About -> str("about.title")
}
