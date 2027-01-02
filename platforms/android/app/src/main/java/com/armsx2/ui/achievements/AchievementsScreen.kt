package com.armsx2.ui.achievements

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.platform.LocalFocusManager
import com.armsx2.ui.home.LibraryKeyboard
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.withLink
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import coil.compose.AsyncImage
import com.armsx2.GameInfo
import com.armsx2.i18n.str
import com.armsx2.ui.common.AchievementProgressLabel
import com.armsx2.ui.common.ArmsBackdrop
import com.armsx2.ui.common.CompletedSoftcoreColor
import com.armsx2.ui.common.GameCoverArt
import com.armsx2.ui.common.rememberGameCovers
import com.armsx2.ui.common.MasteredHardcoreColor
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.EmptyState
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.common.SettingSwitchRow
import com.armsx2.ui.common.StatusChip
import com.armsx2.ui.settings.controllerFocusable
import com.armsx2.ui.theme.Danger
import androidx.compose.ui.graphics.Color
import com.armsx2.ui.theme.Success
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

@Composable
fun AchievementsScreen(onBack: () -> Unit, viewModel: AchievementsViewModel = viewModel()) {
    val state = viewModel.state.value
    LaunchedEffect(Unit) {
        while (true) {
            viewModel.refresh()
            delay(3000)
        }
    }
    // A library game whose whole set is open beside the options (its serial), and a count the
    // refresh button bumps so that set is fetched again too.
    var openGame by rememberSaveable { mutableStateOf<String?>(null) }
    var setRefresh by remember { mutableIntStateOf(0) }
    // Opening a game hands the pad's selection to its set's back button, and closing it hands it
    // back to the game's row. Left alone, the row going away passed it to the first control on the
    // screen, and the page scrolled back to the top to show it.
    val openSet = { serial: String ->
        padSelectOnArrival("ra.libraryGame.back")
        openGame = serial
    }
    val closeGame = {
        openGame?.let { padSelectOnArrival("ra.libraryGame.$it") }
        openGame = null
    }
    // Back, from the pad, the system or the top bar, closes an open game's list before the screen.
    DisposableEffect(openGame) {
        val nav = com.armsx2.navigation.UiNavigator
        if (openGame != null) nav.innerBack = closeGame
        onDispose { if (nav.innerBack === closeGame) nav.innerBack = null }
    }
    androidx.activity.compose.BackHandler(enabled = openGame != null, onBack = closeGame)
    // The library's list only shows with no game loaded; one starting takes that list away.
    LaunchedEffect(state.gameLoaded) { if (state.gameLoaded) openGame = null }

    // Side by side, the options and the list each scroll on their own, so a long game list does not
    // carry the options away with it. One above the other, the page scrolls.
    val pageScroll = rememberScrollState()
    val optionsScroll = rememberScrollState()
    val listScroll = rememberScrollState()
    val gameScroll = rememberScrollState()
    ArmsBackdrop {
        BoxWithConstraints(Modifier.fillMaxSize()) {
            val sideBySide = state.loggedIn && maxWidth >= 820.dp
            // The pad's Up/Down stay in their column there, and Left/Right go across.
            if (sideBySide) com.armsx2.ui.settings.ColumnControllerNav(strict = true)
            Column(Modifier.fillMaxSize().then(if (sideBySide) Modifier else Modifier.verticalScroll(pageScroll))) {
                ArmsTopBar(
                    title = "RetroAchievements",
                    leading = { RoundAction("←", str("action.back"), { if (openGame != null) closeGame() else onBack() }) },
                    actions = {
                        if (state.loggedIn) {
                            if (state.avatarUrl.isNotBlank()) {
                                AsyncImage(
                                    state.avatarUrl,
                                    state.userName,
                                    Modifier.size(34.dp).clip(CircleShape),
                                    contentScale = ContentScale.Crop,
                                )
                            }
                            // Both totals: hardcore points (red) and softcore points (blue), then
                            // RetroPoints (white, as RA shows them) when a Web API key is set.
                            StatusChip("${state.score} HC", Danger)
                            StatusChip("${state.softcoreScore} SC")
                            val retroPoints = com.armsx2.RaLibrary.retroPoints.longValue
                            LaunchedEffect(Unit) { com.armsx2.RaLibrary.refreshRetroPoints() }
                            if (retroPoints >= 0) StatusChip("$retroPoints RetroPoints", Color.White)
                            RoundAction("↻", str("games.card.refresh"), {
                                viewModel.refresh()
                                com.armsx2.RaLibrary.refreshRetroPoints(force = true)
                                if (openGame != null) setRefresh++
                            })
                        }
                    },
                )
                if (!state.loggedIn) {
                    LoginPanel(state.loading, viewModel::login, Modifier.fillMaxWidth())
                } else {
                    // Beside the options: the running game's set, or with no game the library's
                    // progress, where a game opens to its whole set.
                    val list: @Composable (Modifier) -> Unit = { m ->
                        if (state.gameLoaded) AchievementList(state, if (sideBySide) m.verticalScroll(gameScroll) else m)
                        else LibraryProgressList(
                            openGame, openSet, closeGame, setRefresh, state.bonusSets,
                            if (sideBySide) listScroll else pageScroll, ownScroll = sideBySide, m,
                        )
                    }
                    if (!sideBySide) {
                        Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
                            AchievementAccount(state, viewModel, Modifier.fillMaxWidth(), compact = true)
                            Spacer(Modifier.height(10.dp))
                            list(Modifier.fillMaxWidth())
                        }
                    } else {
                        Row(
                            Modifier.fillMaxWidth().weight(1f).padding(start = 8.dp, end = 8.dp, bottom = 8.dp),
                            horizontalArrangement = Arrangement.spacedBy(14.dp),
                        ) {
                            AchievementAccount(state, viewModel, Modifier.width(286.dp), compact = false, scroll = optionsScroll)
                            list(Modifier.weight(1f))
                        }
                    }
                }
            }
        }
    }

    state.error?.let { error ->
        com.armsx2.ui.common.NotifyOverlay(
            title = "RetroAchievements",
            message = error,
            onDismiss = viewModel::dismissError,
            idPrefix = "ra.error",
        )
    }

    state.pendingHardcore?.let { enabling ->
        androidx.compose.runtime.DisposableEffect(Unit) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_OPEN)
            onDispose { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_CLOSE) }
        }
        com.armsx2.ui.common.ConfirmOverlay(
            title = str(if (enabling) "ra.hardcore.enable.title" else "ra.hardcore.disable.title"),
            message = str(if (enabling) "ra.hardcore.enable.body" else "ra.hardcore.disable.body"),
            confirmLabel = str(if (enabling) "ra.hardcore.enable.confirm" else "ra.hardcore.disable.confirm"),
            idPrefix = "ra-hardcore",
            onConfirm = viewModel::confirmToggleHardcore,
            onDismiss = viewModel::cancelToggleHardcore,
        )
    }
}

/** With the pad driving, select [id] as soon as it is drawn. Drops the selection meanwhile, so the
 *  control that goes away does not hand it to the first one on the screen. */
private fun padSelectOnArrival(id: String) {
    if (!com.armsx2.ui.common.PadInput.active.value) return
    val nav = com.armsx2.ui.settings.SettingsControllerNav
    nav.clearSelection()
    nav.focusWhenRegistered(null, id)
}

@Composable
private fun AchievementAccount(
    state: AchievementsUiState,
    viewModel: AchievementsViewModel,
    modifier: Modifier,
    compact: Boolean,
    // Beside the list, the options scroll inside their panel; above it, with the page.
    scroll: ScrollState? = null,
) {
    val soundPicker = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri -> if (uri != null) viewModel.setUnlockSound(uri) }
    GlassPanel(modifier) {
        Column(
            scroll?.let { Modifier.verticalScroll(it) } ?: Modifier,
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                SectionTitle(state.userName.ifBlank { str("ra.account.signedIn") }, str("ra.options.header"), Modifier.weight(1f))
                // The running game's count, of its own set; from the library there is no game to count.
                if (state.gameLoaded) {
                    val base = state.items.baseSet(state.subsets)
                    StatusChip("${base.count { it.unlocked }} / ${base.size}")
                }
            }
            LibraryProgressSection()
            // Everything below is a standard setting: in-game it is this game's own, which
            // outranks the global value; from the library it is the global value every game
            // without its own follows. Say which, since the screen looks the same either way.
            Text(
                if (state.perGame) str("ra.scope.game").format(state.scopeTitle.ifBlank { str("ra.scope.thisGame") })
                else str("ra.scope.global"),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            // A quiet link under the scope line rather than a full-width button: in the in-game
            // tab's narrow column the old outlined button wrapped its label into a two-line pill
            // that dwarfed the setting rows around it. Only there when this game has its own.
            if (state.perGame && state.hasGameOverrides) {
                val useGlobal = { viewModel.useGlobalSettings() }
                TextButton(
                    onClick = useGlobal,
                    contentPadding = PaddingValues(horizontal = 4.dp, vertical = 0.dp),
                    modifier = Modifier.controllerFocusable("ra.useGlobal", onConfirm = useGlobal),
                ) {
                    Text("\u21BA  " + str("ra.scope.useGlobal"), style = MaterialTheme.typography.labelLarge)
                }
            }
            SettingSwitchRow(
                title = str(if (state.perGame) "ra.enable.thisGame" else "ra.enable.label"),
                description = str("ra.enable.description"),
                checked = state.enabled,
                onCheckedChange = { viewModel.setEnabled(it) },
                modifier = Modifier.controllerFocusable(
                    "ra.enabled",
                    onConfirm = { viewModel.setEnabled(!state.enabled) },
                ),
            )
            SettingSwitchRow(
                title = str("ra.mode.hardcore"),
                description = str("patches.hardcoreNoticeCheatsDisabled"),
                checked = state.hardcore,
                onCheckedChange = { viewModel.requestToggleHardcore() },
                modifier = Modifier.controllerFocusable(
                    "ra.hardcore",
                    onConfirm = { viewModel.requestToggleHardcore() },
                ),
            )
            SettingSwitchRow(
                title = str("ra.options.unlockNotifications"),
                description = str("ra.options.unlockNotifications.desc"),
                checked = state.notifications,
                onCheckedChange = { viewModel.setOption("notifications", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.notifications",
                    onConfirm = { viewModel.setOption("notifications", !state.notifications) },
                ),
            )
            // How long an unlock toast lingers (seconds). Only meaningful while unlock toasts are on,
            // so it slides in under the toggle like the sound-volume row does.
            if (state.notifications) {
                com.armsx2.ui.settings.IntSliderRow(
                    label = str("ra.options.notifDuration"),
                    value = state.notificationsDuration,
                    min = 3,
                    max = 30,
                    description = str("ra.options.notifDuration.desc"),
                    valueFormatter = { "${it}s" },
                    onChange = { viewModel.setOptionInt("notificationsDuration", it) },
                )
            }
            SettingSwitchRow(
                title = str("ra.options.leaderboardNotifications"),
                description = str("ra.options.leaderboardNotifications.desc"),
                checked = state.leaderboardNotifications,
                onCheckedChange = { viewModel.setOption("leaderboardNotifications", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.leaderboardNotifications",
                    onConfirm = { viewModel.setOption("leaderboardNotifications", !state.leaderboardNotifications) },
                ),
            )
            if (state.leaderboardNotifications) {
                com.armsx2.ui.settings.IntSliderRow(
                    label = str("ra.options.lbDuration"),
                    value = state.leaderboardsDuration,
                    min = 3,
                    max = 30,
                    description = str("ra.options.lbDuration.desc"),
                    valueFormatter = { "${it}s" },
                    onChange = { viewModel.setOptionInt("leaderboardsDuration", it) },
                )
            }
            // Where unlock/leaderboard toasts appear on screen (native OsdOverlayPos). Shown whenever
            // either notification type is on.
            if (state.notifications || state.leaderboardNotifications) {
                PositionGridPicker(
                    label = str("ra.options.notifLocation"),
                    idPrefix = "ra.notifPos",
                    current = state.notificationPosition,
                    values = OSD_OVERLAY_POS_VALUES,
                    onSelect = { viewModel.setOptionInt("notificationPosition", it) },
                )
            }
            // Size of the popups and of the in-game indicators, text and icons alike. Asked for
            // because the stock size is hard to read on a handheld.
            com.armsx2.ui.settings.IntSliderRow(
                label = str("ra.options.notifSize"),
                value = state.notificationScale,
                min = 50,
                max = 250,
                description = str("ra.options.notifSize.desc"),
                valueFormatter = { "$it%" },
                onReset = { viewModel.setOptionInt("notificationScale", 100) },
                onChange = { viewModel.setOptionInt("notificationScale", it) },
            )
            SettingSwitchRow(
                title = str("ra.options.inGameIndicators"),
                description = str("ra.options.inGameIndicators.desc"),
                checked = state.overlays,
                onCheckedChange = { viewModel.setOption("overlays", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.overlays",
                    onConfirm = { viewModel.setOption("overlays", !state.overlays) },
                ),
            )
            SettingSwitchRow(
                title = str("ra.options.leaderboardTrackers"),
                description = str("ra.options.leaderboardTrackers.desc"),
                checked = state.lbOverlays,
                onCheckedChange = { viewModel.setOption("lbOverlays", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.lbOverlays",
                    onConfirm = { viewModel.setOption("lbOverlays", !state.lbOverlays) },
                ),
            )
            // Where challenge indicators / leaderboard trackers sit (native AchievementOverlayPosition).
            // Shown whenever either indicator type is on.
            if (state.overlays || state.lbOverlays) {
                PositionGridPicker(
                    label = str("ra.options.indicatorLocation"),
                    idPrefix = "ra.indicatorPos",
                    current = state.overlayPosition,
                    values = ACH_OVERLAY_POS_VALUES,
                    onSelect = { viewModel.setOptionInt("overlayPosition", it) },
                )
            }
            SettingSwitchRow(
                title = str("ra.options.soundEffects"),
                description = str("ra.options.soundEffects.desc"),
                checked = state.soundEffects,
                onCheckedChange = { viewModel.setOption("soundEffects", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.soundEffects",
                    onConfirm = { viewModel.setOption("soundEffects", !state.soundEffects) },
                ),
            )
            // Volume of that unlock sound — only meaningful while the effect is on, so it slides
            // in right under the toggle. App-side (MediaPlayer), no .wav editing needed.
            if (state.soundEffects) {
                com.armsx2.ui.settings.IntSliderRow(
                    label = str("ra.options.soundVolume"),
                    value = state.soundVolume,
                    min = 0,
                    max = 100,
                    description = str("ra.options.soundVolume.desc"),
                    valueFormatter = { if (it == 0) "Muted" else "${it}%" },
                    onChange = { viewModel.setSoundVolume(it) },
                )
            }
            // Achievement modes. Toggling reloads the RA session (no VM reset); the native
            // rc_client setters already exist, so these are plain option toggles.
            SettingSwitchRow(
                title = str("ra.options.encoreMode"),
                description = str("ra.options.encoreMode.desc"),
                checked = state.encoreMode,
                onCheckedChange = { viewModel.setOption("encoreMode", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.encoreMode",
                    onConfirm = { viewModel.setOption("encoreMode", !state.encoreMode) },
                ),
            )
            SettingSwitchRow(
                title = str("ra.options.spectatorMode"),
                description = str("ra.options.spectatorMode.desc"),
                checked = state.spectatorMode,
                onCheckedChange = { viewModel.setOption("spectatorMode", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.spectatorMode",
                    onConfirm = { viewModel.setOption("spectatorMode", !state.spectatorMode) },
                ),
            )
            SettingSwitchRow(
                title = str("ra.options.unofficialTestMode"),
                description = str("ra.options.unofficialTestMode.desc"),
                checked = state.unofficialTestMode,
                onCheckedChange = { viewModel.setOption("unofficialTestMode", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.unofficialTestMode",
                    onConfirm = { viewModel.setOption("unofficialTestMode", !state.unofficialTestMode) },
                ),
            )
            SettingSwitchRow(
                title = str("ra.options.bonusSets"),
                description = str("ra.options.bonusSets.desc"),
                checked = state.bonusSets,
                onCheckedChange = { viewModel.setOption("bonusSets", it) },
                modifier = Modifier.controllerFocusable(
                    "ra.bonusSets",
                    onConfirm = { viewModel.setOption("bonusSets", !state.bonusSets) },
                ),
            )
            Surface(
                onClick = { soundPicker.launch(arrayOf("audio/*")) },
                modifier = Modifier.fillMaxWidth().controllerFocusable(
                    "ra.unlockSound",
                    onConfirm = { soundPicker.launch(arrayOf("audio/*")) },
                ),
                shape = RoundedCornerShape(22.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.42f)),
            ) {
                Row(
                    Modifier.defaultMinSize(minHeight = 78.dp).padding(horizontal = 16.dp, vertical = 14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(Modifier.weight(1f)) {
                        Text(str("ra.options.unlockSound"), style = MaterialTheme.typography.titleMedium)
                        Text(
                            state.unlockSoundName ?: str("ra.options.unlockSound.default"),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Spacer(Modifier.width(12.dp))
                    if (state.unlockSoundName != null) {
                        TextButton(
                            onClick = { viewModel.clearUnlockSound() },
                            modifier = Modifier.controllerFocusable(
                                "ra.unlockSound.reset",
                                onConfirm = { viewModel.clearUnlockSound() },
                            ),
                        ) { Text(str("action.reset")) }
                    } else {
                        Text("›", style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.primary)
                    }
                }
            }
            TextButton(
                onClick = viewModel::logout,
                modifier = Modifier.controllerFocusable("ra.logout", onConfirm = { viewModel.logout() }),
            ) { Text(str("ra.account.logout")) }
        }
    }
}

@Composable
private fun AchievementList(state: AchievementsUiState, modifier: Modifier) {
    // Show subset tabs (Base Set / Bonus Subset / …) only when a game actually has more than
    // one subset; otherwise the list looks exactly as before. The selection survives the 3s
    // poll (rememberSaveable), re-keyed on the subset id set so it resets when the game changes.
    val hasSubsets = state.subsets.size > 1
    var selectedSubset by rememberSaveable(state.subsets.joinToString { it.id.toString() }) {
        mutableStateOf(state.subsets.firstOrNull()?.id ?: 0)
    }
    // Unlocked/locked filter (DuckStation-style). Applied within the selected subset; survives the
    // 3s poll. The pill counts come from the subset-scoped list so they track what's actually shown.
    var filter by rememberSaveable { mutableStateOf(AchFilter.ALL) }
    val bySubset = if (hasSubsets) state.items.filter { it.subsetId == selectedSubset } else state.items
    val shown = when (filter) {
        AchFilter.ALL -> bySubset
        AchFilter.UNLOCKED -> bySubset.filter { it.unlocked }
        AchFilter.LOCKED -> bySubset.filter { !it.unlocked }
        AchFilter.MISSABLE -> bySubset.filter { it.type == 1 }
    }
    Column(modifier) {
        SectionTitle(str("scope.game"), shown.size.toString())
        if (hasSubsets) {
            SubsetTabs(state.subsets, selectedSubset, onSelect = { selectedSubset = it })
            Spacer(Modifier.height(10.dp))
        }
        if (bySubset.isNotEmpty()) {
            AchievementFilterTabs(filter, bySubset, onSelect = { filter = it })
            Spacer(Modifier.height(10.dp))
        }
        if (shown.isEmpty()) {
            EmptyState(str("ra.status.noAchievements.title"), str("ra.status.noAchievements.body"), modifier = Modifier.fillMaxWidth().height(220.dp))
        } else {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                // Stops for the pad, so it can walk down a set longer than the screen.
                shown.forEach { item -> AchievementRow(item, focusId = "ra.ach.${item.id}") }
            }
        }
    }
}

@Composable
private fun SubsetTabs(subsets: List<Subset>, selectedId: Int, onSelect: (Int) -> Unit) {
    Row(
        Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        subsets.forEach { sub ->
            val selected = sub.id == selectedId
            Surface(
                shape = RoundedCornerShape(999.dp),
                color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant,
                contentColor = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier
                    .clip(RoundedCornerShape(999.dp))
                    .clickable { onSelect(sub.id) }
                    .controllerFocusable("ra.subset.${sub.id}", onConfirm = { onSelect(sub.id) }),
            ) {
                Text(
                    text = sub.title.ifBlank { str("ra.subset.base") },
                    modifier = Modifier.padding(horizontal = 14.dp, vertical = 7.dp),
                    fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}

// OsdOverlayPos int values in 3x3 grid order (None=0 skipped): TopLeft=1 .. BottomRight=9.
private val OSD_OVERLAY_POS_VALUES = listOf(1, 2, 3, 4, 5, 6, 7, 8, 9)
// AchievementOverlayPosition int values in 3x3 grid order: TopLeft=0 .. BottomRight=8.
private val ACH_OVERLAY_POS_VALUES = listOf(0, 1, 2, 3, 4, 5, 6, 7, 8)

/** A compact 3x3 position picker matching on-screen placement. `values` are the native enum ints in
 *  row-major grid order (TL,TC,TR, CL,C,CR, BL,BC,BR); the two RA position enums use different int
 *  bases, so each caller passes its own list. A dot sits in the cell's screen position so the choice
 *  reads at a glance. Fully controller-navigable — each cell is controllerFocusable. */
@Composable
private fun PositionGridPicker(
    label: String,
    idPrefix: String,
    current: Int,
    values: List<Int>,
    onSelect: (Int) -> Unit,
) {
    Column(Modifier.fillMaxWidth().padding(vertical = 4.dp)) {
        Text(label, style = MaterialTheme.typography.titleSmall)
        Spacer(Modifier.height(6.dp))
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (row in 0..2) {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    for (col in 0..2) {
                        val idx = row * 3 + col
                        val v = values[idx]
                        val sel = v == current
                        val dotAlign = when (row) {
                            0 -> when (col) { 0 -> Alignment.TopStart; 1 -> Alignment.TopCenter; else -> Alignment.TopEnd }
                            1 -> when (col) { 0 -> Alignment.CenterStart; 1 -> Alignment.Center; else -> Alignment.CenterEnd }
                            else -> when (col) { 0 -> Alignment.BottomStart; 1 -> Alignment.BottomCenter; else -> Alignment.BottomEnd }
                        }
                        Surface(
                            shape = RoundedCornerShape(8.dp),
                            color = if (sel) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant,
                            border = BorderStroke(1.dp, if (sel) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline.copy(alpha = 0.4f)),
                            modifier = Modifier
                                .size(width = 46.dp, height = 32.dp)
                                .clip(RoundedCornerShape(8.dp))
                                .clickable { onSelect(v) }
                                .controllerFocusable("$idPrefix.$idx", onConfirm = { onSelect(v) }),
                        ) {
                            Box(Modifier.fillMaxSize().padding(5.dp), contentAlignment = dotAlign) {
                                Box(
                                    Modifier
                                        .size(7.dp)
                                        .clip(CircleShape)
                                        .background(if (sel) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant),
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

private enum class AchFilter { ALL, UNLOCKED, LOCKED, MISSABLE }

/** All / Unlocked / Locked pills over the achievement list. Same pill styling and controller
 *  focus wiring as SubsetTabs; each pill shows its count so progress is visible at a glance. */
@Composable
private fun AchievementFilterTabs(selected: AchFilter, items: List<AchievementItem>, onSelect: (AchFilter) -> Unit) {
    val unlocked = items.count { it.unlocked }
    val missable = items.count { it.type == 1 }
    val tabs = buildList {
        add(Triple(AchFilter.ALL, str("ra.filter.all"), items.size))
        add(Triple(AchFilter.UNLOCKED, str("ra.filter.unlocked"), unlocked))
        add(Triple(AchFilter.LOCKED, str("ra.filter.locked"), items.size - unlocked))
        // Only surface the Missable filter when the set actually has missables (like RA's site),
        // so games with none don't get a noisy always-empty tab.
        if (missable > 0) add(Triple(AchFilter.MISSABLE, str("ra.filter.missable"), missable))
    }
    Row(
        Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        tabs.forEach { (mode, label, count) ->
            val sel = mode == selected
            Surface(
                shape = RoundedCornerShape(999.dp),
                color = if (sel) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant,
                contentColor = if (sel) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier
                    .clip(RoundedCornerShape(999.dp))
                    .clickable { onSelect(mode) }
                    .controllerFocusable("ra.filter.${mode.name}", onConfirm = { onSelect(mode) }),
            ) {
                Text(
                    text = "$label  $count",
                    modifier = Modifier.padding(horizontal = 14.dp, vertical = 7.dp),
                    fontWeight = if (sel) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}

/**
 * Library-wide progress. The core can only report achievements for the game it has loaded, so
 * showing "0/40" on a game never played needs RetroAchievements' own game list — two requests for a
 * whole library, matched by disc hash. That uses the site's **web API key**, which is a separate
 * credential from the login token above, so it has to be pasted in once.
 */
/** Where RetroAchievements exposes the web API key, under its "Keys" section. */
private const val CONTROL_PANEL_URL = "https://retroachievements.org/controlpanel.php"

/** The site itself. Accounts can only be created there — RetroAchievements exposes no signup API,
 *  so without this link the sign-in screen is a dead end for anyone who has not registered yet. */
private const val RA_SITE_URL = "https://retroachievements.org"

@Composable
private fun LibraryProgressSection() {
    val session = com.armsx2.RaLibrary.accountSession
    var key by remember(session) { mutableStateOf(com.armsx2.RaLibrary.webApiKey) }
    val syncing = com.armsx2.RaLibrary.syncing.value
    val result = com.armsx2.RaLibrary.lastResult.value

    Column(Modifier.fillMaxWidth().padding(vertical = 4.dp)) {
        Text(str("ra.library.header"), style = MaterialTheme.typography.titleSmall)
        Text(
            str("ra.library.desc"),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        // Where to get the key. The control-panel link is tappable for touch and activatable from a
        // pad (controllerFocusable below) — this screen is fully gamepad-navigable, and a link that
        // only responded to a finger would be unreachable on a handheld.
        val uriHandler = LocalUriHandler.current
        val openControlPanel = { runCatching { uriHandler.openUri(CONTROL_PANEL_URL) }.let {} }
        val linkLabel = str("ra.library.keyHelp.link")
        val help = str("ra.library.keyHelp")
        Text(
            androidx.compose.ui.text.buildAnnotatedString {
                val split = help.indexOf("%s")
                if (split < 0) {
                    // A translation that dropped the placeholder still has to render its own text,
                    // with the link appended rather than lost.
                    append(help)
                    append(" ")
                } else {
                    append(help.substring(0, split))
                }
                withLink(
                    androidx.compose.ui.text.LinkAnnotation.Url(
                        CONTROL_PANEL_URL,
                        androidx.compose.ui.text.TextLinkStyles(
                            style = androidx.compose.ui.text.SpanStyle(
                                color = MaterialTheme.colorScheme.primary,
                                textDecoration = androidx.compose.ui.text.style.TextDecoration.Underline,
                            ),
                        ),
                    ),
                ) { append(linkLabel) }
                if (split >= 0) append(help.substring(split + 2))
            },
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.controllerFocusable(
                "ra.library.controlPanel",
                onConfirm = openControlPanel,
            ),
        )
        Spacer(Modifier.height(8.dp))
        val updateKey: (String) -> Unit = {
            // Text copied from the site can include trailing whitespace.
            com.armsx2.RaLibrary.ifCurrent(session) {
                key = it.trim()
                com.armsx2.RaLibrary.webApiKey = key
            }
        }
        OutlinedTextField(
            value = key,
            onValueChange = updateKey,
            label = { Text(str("ra.library.apiKey")) },
            singleLine = true,
            visualTransformation = PasswordVisualTransformation(),
            shape = RoundedCornerShape(18.dp),
            modifier = Modifier.fillMaxWidth().loginField("ra.library.apiKey", key, secret = true, update = updateKey),
        )
        // RetroPoints come with the key: fetched once typing settles, no sync needed.
        LaunchedEffect(key) {
            if (key.isNotBlank()) {
                kotlinx.coroutines.delay(1200)
                com.armsx2.RaLibrary.refreshRetroPoints(force = true)
            }
        }
        Spacer(Modifier.height(8.dp))
        val canSync = !syncing && key.isNotEmpty()
        val sync = {
            if (canSync && !com.armsx2.RaLibrary.syncNow()) {
                com.armsx2.RaLibrary.lastResult.value = com.armsx2.i18n.I18n.get("ra.library.notReady")
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Button(
                onClick = sync,
                enabled = canSync,
                shape = RoundedCornerShape(18.dp),
                modifier = Modifier.controllerFocusable(
                    "ra.library.sync", RoundedCornerShape(18.dp), onConfirm = sync,
                ),
            ) {
                if (syncing) {
                    CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp)
                    Spacer(Modifier.width(8.dp))
                }
                Text(str(if (syncing) "ra.library.syncing" else "ra.library.sync"))
            }
            if (result.isNotEmpty() && !syncing) {
                Spacer(Modifier.width(10.dp))
                Text(
                    result,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@Composable
private fun Modifier.loginField(id: String, value: String, secret: Boolean = false, update: (String) -> Unit): Modifier {
    if (!com.armsx2.BuildConfig.LINUX) return this
    val focus = LocalFocusManager.current
    return controllerFocusable(id, onConfirm = {
        focus.clearFocus()
        LibraryKeyboard.open(value, placeholder = "", punctuation = true, password = secret, onDone = update)
    })
}

@Composable
private fun LoginPanel(loading: Boolean, onLogin: (String, String) -> Unit, modifier: Modifier) {
    val uriHandler = LocalUriHandler.current
    var username by remember { mutableStateOf("") }
    var password by remember { mutableStateOf("") }
    Box(modifier, contentAlignment = Alignment.Center) {
        GlassPanel(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 12.dp).widthIn(max = 460.dp)) {
            Column {
                SectionTitle(str("ralogin.title"), str("ra.status.notSignedIn.body"))
                Spacer(Modifier.height(16.dp))
                OutlinedTextField(
                    username,
                    { username = it },
                    label = { Text(str("ralogin.username.label")) },
                    singleLine = true,
                    shape = RoundedCornerShape(18.dp),
                    modifier = Modifier.fillMaxWidth().loginField("ra.username", username) { username = it },
                )
                Spacer(Modifier.height(10.dp))
                OutlinedTextField(
                    value = password,
                    onValueChange = { password = it },
                    label = { Text(str("ralogin.password.label")) },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    shape = RoundedCornerShape(18.dp),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                    modifier = Modifier.fillMaxWidth().loginField("ra.password", password, secret = true) { password = it },
                )
                Spacer(Modifier.height(15.dp))
                Button(
                    onClick = { onLogin(username, password) },
                    enabled = !loading,
                    shape = RoundedCornerShape(18.dp),
                    modifier = Modifier.fillMaxWidth().controllerFocusable("ra.login", RoundedCornerShape(18.dp), onConfirm = { onLogin(username, password) }),
                ) {
                    if (loading) {
                        CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp)
                        Spacer(Modifier.width(8.dp))
                    }
                    Text(if (loading) str("ralogin.signingIn") else str("ralogin.signIn"))
                }
                // Escape hatch for a stuck custom/offline RA server override ([Achievements] Host,
                // set by loopback-proxy tools via RetroAchievementsHostOverrideReceiver). With the
                // proxy gone, every request dies with "No response" and there was no in-app way
                // out. Clearing an absent override is a harmless no-op.
                Spacer(Modifier.height(6.dp))
                TextButton(
                    onClick = { runCatching { kr.co.iefriends.pcsx2.NativeApp.clearAchievementsHostOverride() } },
                    modifier = Modifier.fillMaxWidth().controllerFocusable(
                        "ra.serverReset",
                        onConfirm = { runCatching { kr.co.iefriends.pcsx2.NativeApp.clearAchievementsHostOverride() } },
                    ),
                ) { Text(str("ra.server.reset")) }
                Text(
                    str("ra.server.reset.desc"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                // An account cannot be created from here — RA exposes no signup API — so somebody
                // without one reaches this screen and has nowhere to go. Link the site out.
                Spacer(Modifier.height(10.dp))
                val openSite = { runCatching { uriHandler.openUri(RA_SITE_URL) }.let {} }
                TextButton(
                    onClick = openSite,
                    modifier = Modifier.fillMaxWidth().controllerFocusable(
                        "ra.website", onConfirm = openSite,
                    ),
                ) { Text(str("ra.website.open")) }
            }
        }
    }
}

/**
 * The list beside the options when no game is loaded: every library game with achievement progress
 * on record (synced with the Web API key, or captured while playing), counted as the library's own
 * cards count it. A game opens to its whole set.
 */
@Composable
private fun LibraryProgressList(
    openSerial: String?,
    onOpen: (String) -> Unit,
    onClose: () -> Unit,
    refresh: Int,
    bonusSets: Boolean,
    // The scroll the list sits in: its own beside the options ([ownScroll]), else the page's.
    scroll: ScrollState,
    ownScroll: Boolean,
    modifier: Modifier,
) {
    val context = LocalContext.current
    var games by remember { mutableStateOf<List<GameInfo>?>(null) }
    LaunchedEffect(Unit) {
        games = withContext(Dispatchers.IO) { com.armsx2.RaLibrary.cachedLibrary(context) }
    }
    val revision = com.armsx2.PlayTime.revision.value
    val rows = remember(games, revision) { games?.let(com.armsx2.RaLibrary::libraryProgress).orEmpty() }
    // Where the list stood when a game opened, so that closing the game comes back to the same place.
    var openedAt by remember { mutableStateOf<Int?>(null) }
    val open = openSerial?.let { serial -> rows.firstOrNull { it.first.serial == serial } }
    if (open != null) {
        // Beside the options a set scrolls on its own, from its top.
        val setScroll = remember(open.first.serial) { ScrollState(0) }
        LibraryGameSet(open.first, open.second, refresh, bonusSets, onClose, if (ownScroll) modifier.verticalScroll(setScroll) else modifier)
        return
    }
    openedAt?.let { at ->
        LaunchedEffect(at) {
            withFrameNanos { } // the list laid out again first
            scroll.scrollTo(at)
            openedAt = null
        }
    }
    Column(if (ownScroll) modifier.verticalScroll(scroll) else modifier) {
        SectionTitle(str("ra.library.header"), rows.size.toString())
        Spacer(Modifier.height(10.dp))
        when {
            games == null -> Unit
            rows.isEmpty() -> EmptyState(
                str("ra.library.empty.title"),
                str("ra.library.empty.body"),
                modifier = Modifier.fillMaxWidth().height(220.dp),
            )
            else -> Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                val covers = rememberGameCovers()
                rows.forEach { (game, progress) ->
                    LibraryGameRow(game, progress, covers) {
                        openedAt = scroll.value
                        game.serial?.let(onOpen)
                    }
                }
            }
        }
    }
}

@Composable
private fun LibraryGameRow(
    game: GameInfo,
    progress: com.armsx2.PlayTime.Progress,
    covers: Map<String, java.io.File>?,
    onOpen: () -> Unit,
) {
    val shape = RoundedCornerShape(17.dp)
    Surface(
        onClick = onOpen,
        modifier = Modifier.fillMaxWidth().controllerFocusable("ra.libraryGame.${game.serial}", shape, onConfirm = onOpen),
        shape = shape,
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.45f)),
    ) {
        Row(Modifier.padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
            GameCoverArt(game, Modifier.width(44.dp).aspectRatio(0.72f), covers)
            Spacer(Modifier.width(13.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Text(
                    game.displayTitle(com.armsx2.EnglishTitles.enabled.value),
                    style = MaterialTheme.typography.titleMedium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                // The bar follows the figure the label leads with: hardcore once there is any.
                val lead = if (progress.hardcore > 0) progress.hardcore else progress.softcore
                LinearProgressIndicator(
                    progress = { lead.toFloat() / progress.total },
                    modifier = Modifier.fillMaxWidth().height(5.dp).clip(RoundedCornerShape(50)),
                    color = when {
                        progress.masteredHardcore -> MasteredHardcoreColor
                        progress.hardcore == 0 && progress.masteredSoftcore -> CompletedSoftcoreColor
                        else -> MaterialTheme.colorScheme.primary
                    },
                    trackColor = MaterialTheme.colorScheme.surfaceVariant,
                )
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    AchievementProgressLabel(progress)
                }
            }
            Spacer(Modifier.width(8.dp))
            Text("›", style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.primary)
        }
    }
}

/**
 * One library game's whole set, fetched from RetroAchievements with the Web API key: every
 * achievement with its badge, which the player has and since when. Laid out as the running game's
 * list is, filters included, and with [bonusSets] on, its bonus sets under tabs of their own as the
 * running game's are.
 */
@Composable
private fun LibraryGameSet(
    game: GameInfo,
    progress: com.armsx2.PlayTime.Progress,
    refresh: Int,
    bonusSets: Boolean,
    onClose: () -> Unit,
    modifier: Modifier,
) {
    val serial = game.serial.orEmpty()
    // The refresh count when the game was opened: a press of refresh after that fetches again.
    val openedAt = remember(serial) { refresh }
    LaunchedEffect(serial, refresh) { com.armsx2.RaLibrary.loadGameSet(game, bonusSets, force = refresh != openedAt) }
    val retry = { com.armsx2.RaLibrary.loadGameSet(game, bonusSets, force = true) }
    val set = com.armsx2.RaLibrary.gameSets[serial]
    val loaded = set as? com.armsx2.RaLibrary.GameSet.Loaded
    val items = loaded?.items
    // Bonus Sets turned on beside a set fetched without them: they are fetched now, so the switch
    // shows on the list it sits beside.
    val bonusMissing = bonusSets && loaded != null && loaded.bonus == null
    LaunchedEffect(serial, bonusMissing) { if (bonusMissing) com.armsx2.RaLibrary.loadGameSet(game, bonusSets = true) }
    val tabs = if (bonusSets) loaded?.bonus?.subsets.orEmpty() else emptyList()
    val withBonus = loaded?.withBonus.takeIf { bonusSets && tabs.size > 1 }
    var selectedSet by rememberSaveable(serial, tabs.joinToString { it.id.toString() }) {
        mutableStateOf(tabs.firstOrNull()?.id ?: 0)
    }
    // The pills count the set picked, as on the running game's list.
    val bySet = withBonus?.filter { it.subsetId == selectedSet } ?: items
    var filter by rememberSaveable(serial) { mutableStateOf(AchFilter.ALL) }
    // Under the options (a narrow screen), the page is still where the list was: bring the set's
    // head into view. Beside them, the set's own scroll already starts at its top.
    val head = remember { BringIntoViewRequester() }
    LaunchedEffect(serial) { runCatching { head.bringIntoView() } }
    Column(modifier) {
        Row(Modifier.bringIntoViewRequester(head), verticalAlignment = Alignment.CenterVertically) {
            RoundAction("←", str("action.back"), onClose, controllerId = "ra.libraryGame.back")
            Spacer(Modifier.width(12.dp))
            SectionTitle(
                game.displayTitle(com.armsx2.EnglishTitles.enabled.value),
                str("ra.library.header"),
                Modifier.weight(1f),
            )
            if (items != null) {
                StatusChip("${items.count { it.unlocked }} / ${items.size}")
            } else {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    AchievementProgressLabel(progress)
                }
            }
        }
        Spacer(Modifier.height(10.dp))
        val boxed = Modifier.fillMaxWidth().height(240.dp)
        when {
            withBonus == null && items != null && items.isEmpty() ->
                EmptyState(str("ra.status.noAchievements.title"), str("ra.status.noAchievements.body"), modifier = boxed)
            bySet != null -> {
                if (withBonus != null) {
                    SubsetTabs(tabs, selectedSet, onSelect = { selectedSet = it })
                    Spacer(Modifier.height(10.dp))
                }
                AchievementFilterTabs(filter, bySet, onSelect = { filter = it })
                Spacer(Modifier.height(10.dp))
                val shown = when (filter) {
                    AchFilter.ALL -> bySet
                    AchFilter.UNLOCKED -> bySet.filter { it.unlocked }
                    AchFilter.LOCKED -> bySet.filter { !it.unlocked }
                    AchFilter.MISSABLE -> bySet.filter { it.type == 1 }
                }
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    // Stops for the pad, so it can walk down a set longer than the screen.
                    shown.forEach { item -> AchievementRow(item, focusId = "ra.libraryAch.${item.id}") }
                }
            }
            set === com.armsx2.RaLibrary.GameSet.NeedKey ->
                EmptyState(str("ra.library.apiKey"), str("ra.library.needKey"), str("games.card.refresh"), retry, boxed)
            set === com.armsx2.RaLibrary.GameSet.Failed ->
                EmptyState(str("ra.library.loadFailed"), str("ra.library.loadFailed.body"), str("games.card.refresh"), retry, boxed)
            else -> Box(boxed, contentAlignment = Alignment.Center) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                    Spacer(Modifier.width(10.dp))
                    Text(str("ra.status.loading.title"), color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
    }
}

@Composable
private fun AchievementRow(item: AchievementItem, focusId: String? = null) {
    Surface(
        Modifier.fillMaxWidth().then(
            if (focusId != null) Modifier.controllerFocusable(focusId, RoundedCornerShape(17.dp)) else Modifier,
        ),
        shape = RoundedCornerShape(17.dp),
        color = if (item.unlocked) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, if (item.unlocked) MaterialTheme.colorScheme.primary.copy(alpha = 0.55f) else MaterialTheme.colorScheme.outline.copy(alpha = 0.45f)),
    ) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            if (item.iconUrl.isNotBlank()) {
                AsyncImage(item.iconUrl, item.title, Modifier.size(52.dp).clip(RoundedCornerShape(12.dp)), contentScale = ContentScale.Crop)
            } else {
                Surface(Modifier.size(52.dp), shape = RoundedCornerShape(12.dp), color = MaterialTheme.colorScheme.surfaceVariant) {
                    Box(contentAlignment = Alignment.Center) { Text("★") }
                }
            }
            Spacer(Modifier.width(13.dp))
            Column(Modifier.weight(1f)) {
                Text(item.title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(item.description, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
                if (item.progress.isNotBlank()) Text(item.progress, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
                else if (item.unlockedOn.isNotBlank()) Text(item.unlockedOn, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
            }
            Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(4.dp)) {
                // Type badge beside the points — restores the "Missable"/Progression/Win pill lost
                // in the 2026-07 UI rebuild (b970da7e). Standard (type 0) shows no badge.
                when (item.type) {
                    1 -> StatusChip(str("ra.typeChip.missable"), Color(0xFFF5A623))
                    2 -> StatusChip(str("ra.typeChip.progression"), MaterialTheme.colorScheme.primary)
                    3 -> StatusChip(str("ra.typeChip.win"), Color(0xFFF5C451))
                }
                StatusChip("${item.points} pts", if (item.unlocked) Success else MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}
