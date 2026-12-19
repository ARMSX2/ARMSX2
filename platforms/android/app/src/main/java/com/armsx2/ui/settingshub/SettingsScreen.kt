package com.armsx2.ui.settingshub

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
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
import androidx.compose.material3.TextButton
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
import com.armsx2.ui.settings.SegmentedRow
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
    /** -1 = previous tab, +1 = next. Null whenever the settings screen isn't showing. */
    @Volatile
    var cycle: ((Int) -> Unit)? = null

    /** Returns true when Back was consumed by the topic directory navigation. */
    @Volatile
    var back: (() -> Boolean)? = null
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
                ?: runCatching { kr.co.iefriends.pcsx2.NativeApp.getPauseGameSerial() }.getOrNull()
                    ?.substringBefore(" (")?.trim()?.takeIf(String::isNotBlank)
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
    var browsing by remember(initialCategory, game?.uri) {
        mutableStateOf(initialCategory == SettingsCategory.General)
    }
    var directoryReturnId by remember { mutableStateOf<String?>(null) }
    var pendingJump by remember { mutableStateOf<PendingSettingsJump?>(null) }
    val screenScroll = rememberScrollState()
    val ui = viewModel.uiState.value
    val displayedCategory = if (gameSpecific && ui.category == SettingsCategory.General)
        SettingsCategory.Performance else ui.category
    var loaded by remember(initialCategory, game?.uri) { mutableStateOf(false) }
    val contentReady = loaded && ui.serial == scopeSerial && ui.game?.uri == scopeGame?.uri
    LaunchedEffect(initialCategory, game?.uri) {
        viewModel.load(initialCategory, scopeGame, scopeSerial)
        if (gameSpecific && !gameMetadataAvailable &&
            initialCategory in listOf(SettingsCategory.Info, SettingsCategory.Patches)) browsing = true
        loaded = true
    }
    val navLayer = remember { "settings.hub.${java.util.UUID.randomUUID()}" }
    val settingsNav = com.armsx2.ui.settings.SettingsControllerNav
    DisposableEffect(navLayer) {
        settingsNav.pushLayer(navLayer)
        onDispose { settingsNav.popLayer(navLayer) }
    }

    fun openCategory(category: SettingsCategory, label: String?, sections: List<String>, focusId: String? = null) {
        browsing = false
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
            directoryReturnId = null
            if (result.achievements) openAchievements()
            else openCategory(
                result.category,
                if (result.isTopic) result.sections.lastOrNull() else result.label,
                result.sections,
                result.focusId,
            )
        }
    }
    val back: () -> Unit = {
        if (!browsing) {
            pendingJump = null
            browsing = true
        } else onBack()
    }
    androidx.activity.compose.BackHandler(enabled = !browsing && !SettingsSearch.visible.value && !showReset) { back() }
    LaunchedEffect(browsing, displayedCategory, contentReady, pendingJump) {
        if (!contentReady) return@LaunchedEffect
        if (browsing) {
            val id = directoryReturnId
            if (id == null) {
                screenScroll.scrollTo(0)
                if (com.armsx2.ui.common.PadInput.active.value) {
                    val firstTopic = "section." + com.armsx2.i18n.I18n.get("hub.topic.game")
                    if (!settingsNav.selectById(firstTopic)) settingsNav.focusWhenRegistered(navLayer, firstTopic)
                }
            } else if (!settingsNav.selectById(id)) {
                settingsNav.focusWhenRegistered(navLayer, id)
            }
            return@LaunchedEffect
        }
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
                nav.selectById("settings.action.topics")
            }
        } else {
            nav.selectById("settings.action.topics")
        }
        pendingJump = null
    }
    val categories = settingsDestinations(gameSpecific, gameMetadataAvailable).map { it.category }.distinct()
    DisposableEffect(browsing, displayedCategory, gameSpecific) {
        SettingsCategoryNav.cycle = { direction ->
            if (!SettingsSearch.visible.value && !showReset && categories.isNotEmpty()) {
                val current = categories.indexOf(displayedCategory)
                val next = if (browsing || current < 0) {
                    if (direction > 0) categories.first() else categories.last()
                } else categories[(current + direction + categories.size) % categories.size]
                openCategory(next, null, emptyList())
            }
        }
        SettingsCategoryNav.back = {
            if (!browsing && !SettingsSearch.visible.value && !showReset) {
                back()
                true
            } else false
        }
        onDispose {
            SettingsCategoryNav.cycle = null
            SettingsCategoryNav.back = null
        }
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
                    title = if (browsing) str("hub.title") else categoryTitle(displayedCategory),
                    subtitle = if (!gameSpecific) str("scope.global")
                    else (scopeGame?.title ?: scopeSerial.orEmpty()) + " · " + str("scope.game"),
                    leading = {
                        // Registered in the settings nav so a controller reaches it (up from the chips).
                        Box(Modifier.controllerFocusable("settings.action.back", CircleShape, onConfirm = back)) {
                            RoundAction("←", str("action.back"), back)
                        }
                    },
                    actions = {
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
                        if (!browsing && contentReady &&
                            (categoryHasResettableSettings(displayedCategory) ||
                                displayedCategory == SettingsCategory.Controls)) {
                            Box(Modifier.controllerFocusable("settings.action.reset", CircleShape, onConfirm = { showReset = true })) {
                                RoundAction("↺", str("action.reset"), { showReset = true })
                            }
                        }
                    },
                )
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
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 13.dp),
                    )
                }
                if (serialContext != null) {
                    // Global ↔ Per-Game switch. Re-load()s the ViewModel for the chosen scope, which
                    // re-hydrates the shared settingsState/scope/serial together (every tab follows).
                    Box(Modifier.padding(horizontal = 8.dp)) {
                        SegmentedRow(
                            label = str("settings.scope.label"),
                            options = listOf(str("scope.global"), str("scope.game")),
                            selectedIndex = if (gameSpecific) 1 else 0,
                            description = scopeContext?.title ?: serialContext,
                            onChange = { idx ->
                                val nextSerial = if (idx == 0) null else serialContext
                                if (nextSerial != scopeSerial) {
                                    scopeSerial = nextSerial
                                    directoryReturnId = null
                                    pendingJump = null
                                    showReset = false
                                    val nextGame = scopeContext?.takeIf { nextSerial != null }
                                    viewModel.load(ui.category, nextGame, nextSerial)
                                    if ((nextSerial != null && ui.category == SettingsCategory.General) ||
                                        (nextSerial == null && ui.category == SettingsCategory.Info) ||
                                        (nextSerial != null && nextGame?.settingsKey != nextSerial &&
                                            ui.category in listOf(SettingsCategory.Info, SettingsCategory.Patches))) {
                                        browsing = true
                                    }
                                }
                            },
                        )
                    }
                }
                if (game != null && serialContext == null) {
                    Text(str("hub.noGameSerial"), Modifier.padding(horizontal = 16.dp))
                }
                if (contentReady) {
                    if (browsing) {
                        SettingsTopics(
                            gameSpecific = gameSpecific,
                            gameMetadataAvailable = gameMetadataAvailable,
                            onSelect = { destination ->
                                directoryReturnId = destination.id
                                val sections = destination.sections.map { com.armsx2.i18n.I18n.get(it) }
                                openCategory(destination.category, sections.lastOrNull(), sections)
                            },
                            onAchievements = openAchievements,
                        )
                    } else {
                        Box(Modifier.padding(horizontal = 12.dp)) {
                            TextButton(
                                onClick = back,
                                modifier = Modifier.controllerFocusable("settings.action.topics", onConfirm = back),
                            ) { Text("‹ " + str("hub.title")) }
                        }
                        CompositionLocalProvider(
                            LocalSettingsSearchOpenSections provides (
                                pendingJump?.takeIf { it.category == displayedCategory }?.sections?.toSet()
                                    ?: emptySet()
                            ),
                        ) {
                            androidx.compose.runtime.key(displayedCategory) {
                                SettingsPanel(displayedCategory, viewModel, Modifier.fillMaxWidth())
                            }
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
    // ~1.5 screenfuls down before it shows, so short pages never get a floating button.
    val show by remember { derivedStateOf { scroll.value > 1500 } }
    if (show) {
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
private fun CategoryContent(category: SettingsCategory, viewModel: SettingsViewModel) {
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
