package com.armsx2.ui.emulation

import androidx.compose.ui.draw.alpha
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.EaseIn
import androidx.compose.animation.core.EaseOut
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.awaitLongPressOrCancellation
import androidx.compose.foundation.gestures.awaitTouchSlopOrCancellation
import androidx.compose.foundation.gestures.drag
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.unit.toSize
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInParent
import com.armsx2.ui.settings.swipeBetweenTabs
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.layout
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.viewmodel.compose.viewModel
import coil.compose.AsyncImage
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.achievements.AchievementItem
import com.armsx2.ui.common.GameCoverArt
import com.armsx2.ui.settings.controllerFocusable
import com.armsx2.ui.settings.overrideMarker
import com.armsx2.ui.touch.TouchControls
import com.armsx2.ui.theme.Danger
import com.armsx2.ui.common.StatusChip
import com.armsx2.ui.theme.Success
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

/** The Friends panel's nav layer: only its controls answer the pad while it is open. */
private const val FRIENDS_NAV_LAYER = "menu.friends"
private const val PEEK_NAV_LAYER = "menu.peek"
private const val DISCS_NAV_LAYER = "menu.discs"

@Composable
fun EmulationMenuScreen(viewModel: EmulationMenuViewModel = viewModel()) {
    val state = viewModel.state.value.copy(settings = InGameOverlay.settingsState.value)
    val scope = rememberCoroutineScope()
    var shown by remember { mutableStateOf(false) }
    var dismissing by remember { mutableStateOf(false) }
    var friendsOpen by remember { mutableStateOf(false) }
    // The menu set aside, the game still paused: to read what is on screen behind the panel.
    // The rail stays (wide layout) and a Show menu pill brings the panel back, as do tapping the
    // game, a rail tab, B, or A on the pill.
    var peeking by remember { mutableStateOf(false) }
    var selectedBeforePeek by remember { mutableStateOf<String?>(null) }
    val peek: () -> Unit = {
        selectedBeforePeek = com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId()
        peeking = true
    }
    val unpeek: () -> Unit = {
        if (peeking) {
            peeking = false
            selectedBeforePeek?.let { com.armsx2.ui.settings.SettingsControllerNav.focusWhenRegistered(null, it) }
        }
    }
    DisposableEffect(peeking) {
        if (!peeking) return@DisposableEffect onDispose {}
        EmulationMenuInputController.overlayDismiss = unpeek
        com.armsx2.ui.settings.SettingsControllerNav.pushLayer(PEEK_NAV_LAYER)
        onDispose {
            EmulationMenuInputController.overlayDismiss = null
            com.armsx2.ui.settings.SettingsControllerNav.popLayer(PEEK_NAV_LAYER)
        }
    }
    val discChoices by DiscSwap.choices
    val choosingDisc = discChoices != null
    DisposableEffect(choosingDisc) {
        if (!choosingDisc) return@DisposableEffect onDispose {}
        EmulationMenuInputController.overlayDismiss = DiscSwap::close
        com.armsx2.ui.settings.SettingsControllerNav.pushLayer(DISCS_NAV_LAYER)
        onDispose {
            EmulationMenuInputController.overlayDismiss = null
            com.armsx2.ui.settings.SettingsControllerNav.popLayer(DISCS_NAV_LAYER)
        }
    }
    LaunchedEffect(choosingDisc) {
        if (choosingDisc) {
            delay(260)
            if (DiscSwap.choices.value != null) com.armsx2.ui.settings.SettingsControllerNav.selectFirstInLayer()
        }
    }
    LaunchedEffect(peeking) {
        if (peeking) {
            delay(220)
            if (peeking) com.armsx2.ui.settings.SettingsControllerNav.selectFirstInLayer()
        }
    }
    // A friend waiting to be let in is answered in the hosting panel, which sits with Friends: the
    // menu opens there, whether it was opened for the question or was already open.
    val hostStatus by com.armsx2.remoteplay.RemotePlayHost.status
    val asking = hostStatus is com.armsx2.remoteplay.RemotePlayHost.Status.Asking
    LaunchedEffect(asking) { if (asking) friendsOpen = true }
    val closeMenu: () -> Unit = remember(viewModel, scope) {
        {
            if (!dismissing) {
                dismissing = true
                shown = false
                // ★ Dispatchers.Main, NOT the composition's own dispatcher. rememberCoroutineScope
                // inherits the composition context, which on Android is AndroidUiDispatcher — it
                // dispatches continuations on CHOREOGRAPHER FRAME CALLBACKS. We have just set
                // shown = false, so once the exit animation settles Compose has nothing left to
                // invalidate, no frame is scheduled, and the continuation after this delay is
                // never dispatched: the VM is simply never told to resume. The game sits paused
                // with the OSD reading "FPS: N/A" until something incidentally causes a frame —
                // which is exactly why tapping the on-screen controls "speeds up" the recovery
                // (touch input schedules a frame) and why waiting also eventually works.
                // Dispatchers.Main is a plain main-looper Handler dispatcher with no frame
                // dependency, so the resume fires on time whether or not anything is drawing.
                scope.launch(Dispatchers.Main) {
                    delay(220)
                    viewModel.dismissHandler = null
                    viewModel.resumeImmediately()
                }
            }
        }
    }

    DisposableEffect(viewModel, closeMenu) {
        viewModel.dismissHandler = closeMenu
        EmulationMenuInputController.bind(viewModel)
        onDispose {
            viewModel.dismissHandler = null
            EmulationMenuInputController.unbind(viewModel)
            SessionOrder.finishArranging()
        }
    }
    LaunchedEffect(Unit) { shown = true }
    // A touch since the pad last moved: the menu reopens on the tab and that tab's scroll, not on the
    // control the pad left, which selecting again would scroll the page back to.
    val padActive = com.armsx2.ui.common.PadInput.active.value
    LaunchedEffect(padActive) {
        if (!padActive) com.armsx2.ui.MenuPlace.note(viewModel.state.value.tab, inContent = false, controlId = null)
    }

    // Hand pad input to the Friends panel while it is open, and give it back on close.
    //
    // The nav registry is shared between the menu and the panel, so ownership has to be explicit:
    // the selection is cleared on both edges, because a selection left pointing at a control on
    // the other side of the transition highlights something the user cannot see.
    // The panel claims its own nav layer while open: the menu stays composed behind it, and without
    // a layer a move could pick one of the menu's controls. Closing hands the selection back to
    // the menu control that opened it.
    DisposableEffect(friendsOpen) {
        if (!friendsOpen) return@DisposableEffect onDispose {}
        EmulationMenuInputController.overlayDismiss = { friendsOpen = false }
        com.armsx2.ui.settings.SettingsControllerNav.pushLayer(FRIENDS_NAV_LAYER)
        onDispose {
            EmulationMenuInputController.overlayDismiss = null
            com.armsx2.ui.settings.SettingsControllerNav.popLayer(FRIENDS_NAV_LAYER)
        }
    }
    // Highlight the panel's first control once it has actually composed. Selecting in the same
    // frame the panel opens would find an empty registry — controllerFocusable only registers
    // items that exist, and the panel's do not until AnimatedVisibility has run.
    LaunchedEffect(friendsOpen) {
        if (friendsOpen) {
            delay(260)
            if (friendsOpen) com.armsx2.ui.settings.SettingsControllerNav.selectFirstInLayer()
        }
    }
    // Back closes the friends overlay first when it is up. Without this, opening Friends and
    // pressing Back would dismiss the entire pause menu and resume the game, which is not what
    // anyone means by "go back" from a panel sitting on top of another panel.
    BackHandler(onBack = {
        when {
            DiscSwap.choices.value != null -> DiscSwap.close()
            peeking -> unpeek()
            friendsOpen -> friendsOpen = false
            SessionOrder.arranging -> SessionOrder.finishArranging()
            state.feature != null -> viewModel.showFeature(null)
            else -> closeMenu()
        }
    })

    com.armsx2.arcade.ArcadeCards.Panel()

    state.pendingHardcore?.let { enabling ->
        androidx.compose.runtime.DisposableEffect(Unit) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_OPEN)
            onDispose { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_CLOSE) }
        }
        // Was an AlertDialog, which is its own focused Android window and so consumed the pad
        // before the Activity dispatcher that owns every D-pad route in this app could see it.
        // The prompt sat on top of the pause menu, which IS pad-navigable, so it read as the
        // controller having gone dead the moment the confirmation appeared.
        com.armsx2.ui.common.ConfirmOverlay(
            title = str(if (enabling) "ra.hardcore.enable.title" else "ra.hardcore.disable.title"),
            message = str(if (enabling) "ra.hardcore.enable.body" else "ra.hardcore.disable.body"),
            confirmLabel = str(if (enabling) "ra.hardcore.enable.confirm" else "ra.hardcore.disable.confirm"),
            idPrefix = "hardcore",
            onConfirm = viewModel::confirmToggleHardcore,
            onDismiss = viewModel::cancelToggleHardcore,
        )
    }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val compact = maxWidth < 700.dp
        // The one place the layout is chosen is the one place that tells the pad which way it
        // runs — compact puts the tabs in a Row above the content, wide puts them in a rail to
        // its right, and the D-pad axis follows from here rather than from a constant that can
        // fall out of step with the UI (which is exactly what it had done).
        androidx.compose.runtime.SideEffect {
            EmulationMenuInputController.tabsHorizontal.value = compact
        }
        // Shader Parameters open over the game: the menu and its shade stand aside so the game is in
        // full view beside the editor, and come back as it closes, where they were.
        val editorUp = com.armsx2.ui.common.ShaderParamsEditor.request.value != null
        AnimatedVisibility(
            visible = shown && !peeking && !editorUp,
            enter = fadeIn(tween(190, easing = EaseOut)),
            exit = fadeOut(tween(190, easing = EaseIn)),
        ) {
            Box(
                Modifier
                    .fillMaxSize()
                    .background(Color.Black.copy(alpha = 0.62f))
                    .clickable(onClick = closeMenu),
            )
        }
        // Peeking: the game is all there is to see, and touching it brings the menu back rather
        // than closing it.
        if (peeking) {
            Box(
                Modifier
                    .fillMaxSize()
                    .clickable(
                        interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() },
                        indication = null,
                        onClick = unpeek,
                    ),
            )
        }
        // Right edge by default, left when the user asks for it. Everything that encodes
        // "which side" moves together — dock alignment, slide direction, which corners are
        // rounded, and which edge gets the inset — because a half-mirrored sheet reads as a
        // rendering bug: rounded on the wrong side, or sliding out of the edge it is glued to.
        val menuLeft by com.armsx2.ui.QuickMenuSide.left
        val slideFrom: (Int) -> Int = if (menuLeft) { w -> -w } else { w -> w }
        AnimatedVisibility(
            visible = shown,
            enter = slideInHorizontally(tween(320, easing = EaseOut), slideFrom),
            exit = slideOutHorizontally(tween(220, easing = EaseIn), slideFrom),
            modifier = Modifier
                .align(if (menuLeft) Alignment.CenterStart else Alignment.CenterEnd)
                .graphicsLayer { alpha = if (editorUp) 0f else 1f },
        ) {
            if (compact) {
                if (!peeking) Surface(
                    modifier = Modifier
                        .fillMaxHeight()
                        .fillMaxWidth(0.96f)
                        .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical)),
                    shape = if (menuLeft) RoundedCornerShape(topEnd = 28.dp, bottomEnd = 28.dp)
                        else RoundedCornerShape(topStart = 28.dp, bottomStart = 28.dp),
                    color = MaterialTheme.colorScheme.surface,
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                    shadowElevation = 22.dp,
                ) {
                    MenuPage(
                        state = state,
                        viewModel = viewModel,
                        compact = true,
                        modifier = Modifier.fillMaxSize(),
                        onOpenFriends = { friendsOpen = true },
                        onPeek = peek,
                    )
                }
            } else {
                Row(
                    modifier = Modifier
                        .fillMaxHeight()
                        .fillMaxWidth(0.64f)
                        .widthIn(max = 900.dp)
                        .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical))
                        .padding(
                            top = 14.dp,
                            start = if (menuLeft) 12.dp else 0.dp,
                            end = if (menuLeft) 0.dp else 12.dp,
                            bottom = 14.dp,
                        ),
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    if (peeking) {
                        Spacer(Modifier.weight(1f))
                    } else Surface(
                        modifier = Modifier.weight(1f).fillMaxHeight(),
                        shape = RoundedCornerShape(28.dp),
                        color = MaterialTheme.colorScheme.surface,
                        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                        shadowElevation = 22.dp,
                    ) {
                        MenuPage(
                            state = state,
                            viewModel = viewModel,
                            compact = false,
                            modifier = Modifier.fillMaxSize(),
                            onOpenFriends = { friendsOpen = true },
                            onPeek = peek,
                        )
                    }
                    Surface(
                        modifier = Modifier.width(76.dp).fillMaxHeight(),
                        shape = RoundedCornerShape(28.dp),
                        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.94f),
                        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                        shadowElevation = 18.dp,
                    ) {
                        MenuRail(state.tab) { tab -> unpeek(); viewModel.selectTab(tab) }
                    }
                }
            }
        }

        // Show menu, while peeking: at the top on the menu's side, clear of the rail in the wide
        // layout. The one controller stop while the panel is away.
        AnimatedVisibility(
            visible = shown && peeking,
            enter = fadeIn(tween(160, easing = EaseOut)),
            exit = fadeOut(tween(120, easing = EaseIn)),
            modifier = Modifier.align(if (menuLeft) Alignment.TopStart else Alignment.TopEnd),
        ) {
            androidx.compose.runtime.CompositionLocalProvider(
                com.armsx2.ui.settings.LocalNavLayer provides PEEK_NAV_LAYER,
            ) {
                val inset = if (compact) 12.dp else 12.dp + 76.dp + 10.dp
                Surface(
                    onClick = unpeek,
                    modifier = Modifier
                        .windowInsetsPadding(WindowInsets.safeDrawing)
                        .padding(
                            top = 14.dp,
                            start = if (menuLeft) inset else 0.dp,
                            end = if (menuLeft) 0.dp else inset,
                        )
                        .controllerFocusable("menu.peek.show", RoundedCornerShape(16.dp), onConfirm = unpeek),
                    shape = RoundedCornerShape(16.dp),
                    color = MaterialTheme.colorScheme.surface.copy(alpha = 0.94f),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                    shadowElevation = 12.dp,
                ) {
                    Row(
                        Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text("☰", color = MaterialTheme.colorScheme.primary, fontWeight = FontWeight.Bold)
                        Text(str("menu.peek.show"), style = MaterialTheme.typography.labelLarge)
                    }
                }
            }
        }

        // Swap Disc's chooser: this game's other discs, over the menu as Friends is, and for the
        // same reason (a Dialog's own window would take the pad away from the menu).
        AnimatedVisibility(
            visible = choosingDisc,
            enter = fadeIn(tween(160, easing = EaseOut)),
            exit = fadeOut(tween(140, easing = EaseIn)),
        ) {
            Box(
                Modifier
                    .fillMaxSize()
                    .background(Color.Black.copy(alpha = 0.72f))
                    .clickable { DiscSwap.close() },
            )
        }
        AnimatedVisibility(
            visible = choosingDisc,
            enter = fadeIn(tween(190, easing = EaseOut)),
            exit = fadeOut(tween(150, easing = EaseIn)),
            modifier = Modifier.align(Alignment.Center),
        ) {
            Surface(
                modifier = Modifier
                    .fillMaxWidth(if (compact) 0.94f else 0.6f)
                    .widthIn(max = 620.dp)
                    .heightIn(max = maxHeight * 0.9f)
                    .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical)),
                shape = RoundedCornerShape(24.dp),
                color = MaterialTheme.colorScheme.surface,
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                shadowElevation = 24.dp,
            ) {
                Column(
                    Modifier.verticalScroll(rememberScrollState()).padding(start = 12.dp, end = 12.dp, bottom = 14.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    androidx.compose.runtime.CompositionLocalProvider(
                        com.armsx2.ui.settings.LocalNavLayer provides DISCS_NAV_LAYER,
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(start = 4.dp, top = 14.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(Modifier.weight(1f)) {
                                Text(str("action.swapDisc"), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
                                Text(
                                    str("action.swapDisc.detail"),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                            TextButton(
                                onClick = DiscSwap::close,
                                modifier = Modifier.controllerFocusable("menu.discs.close", onConfirm = DiscSwap::close),
                            ) { Text(str("action.close")) }
                        }
                        discChoices.orEmpty().forEachIndexed { index, game -> DiscChoiceRow(game, "menu.disc.$index") }
                        DiscChoiceBrowse()
                    }
                }
            }
        }

        // Friends, as its own panel over the menu.
        //
        // Composed here rather than as an AlertDialog on purpose: a Dialog gets its own focused
        // window, and a focused window swallows gamepad keys before our input plumbing ever sees
        // them — the pause menu would stop responding to the pad the moment this opened.
        AnimatedVisibility(
            visible = friendsOpen,
            enter = fadeIn(tween(160, easing = EaseOut)),
            exit = fadeOut(tween(140, easing = EaseIn)),
        ) {
            Box(
                Modifier
                    .fillMaxSize()
                    .background(Color.Black.copy(alpha = 0.72f))
                    .clickable { friendsOpen = false },
            )
        }
        AnimatedVisibility(
            visible = friendsOpen,
            enter = fadeIn(tween(190, easing = EaseOut)),
            exit = fadeOut(tween(150, easing = EaseIn)),
            modifier = Modifier.align(Alignment.Center),
        ) {
            Surface(
                modifier = Modifier
                    .fillMaxWidth(if (compact) 0.94f else 0.6f)
                    .widthIn(max = 620.dp)
                    .fillMaxHeight(0.9f)
                    .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical)),
                shape = RoundedCornerShape(24.dp),
                color = MaterialTheme.colorScheme.surface,
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                shadowElevation = 24.dp,
            ) {
                Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
                    androidx.compose.runtime.CompositionLocalProvider(
                        com.armsx2.ui.settings.LocalNavLayer provides FRIENDS_NAV_LAYER,
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(start = 16.dp, end = 10.dp, top = 14.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(
                                str("friends.title"),
                                style = MaterialTheme.typography.titleMedium,
                                fontWeight = FontWeight.Bold,
                            )
                            // Between the title and Close: whose Discord this is.
                            if (com.armsx2.DiscordPresence.available()) {
                                com.armsx2.ui.friends.SelfChip(
                                    Modifier.weight(1f).padding(horizontal = 12.dp),
                                )
                            } else {
                                Spacer(Modifier.weight(1f))
                            }
                            TextButton(
                                onClick = { friendsOpen = false },
                                modifier = Modifier.controllerFocusable(
                                    "menu.friends.close",
                                    onConfirm = { friendsOpen = false },
                                ),
                            ) { Text(str("action.close")) }
                        }
                        // Hosting sits with Friends: there is no room for another tab in this menu.
                        com.armsx2.remoteplay.RemotePlayHostPanel(
                            Modifier.padding(start = 12.dp, end = 12.dp, top = 10.dp, bottom = 10.dp),
                        )
                        if (com.armsx2.DiscordPresence.available()) {
                            com.armsx2.ui.friends.FriendsPanel(Modifier.padding(horizontal = 12.dp))
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun MenuPage(
    state: EmulationMenuUiState,
    viewModel: EmulationMenuViewModel,
    compact: Boolean,
    modifier: Modifier,
    onOpenFriends: () -> Unit,
    onPeek: () -> Unit,
) {
    val tabScrollStates = remember {
        EmulationMenuTab.entries.associateWith {
            ScrollState(initial = InGameOverlay.menuTabScroll[it.name] ?: 0)
        }
    }
    // Remember each tab's scroll offset when the menu closes so reopening a tab (especially
    // the long Fixes list) returns to where you were instead of snapping back to the top.
    androidx.compose.runtime.DisposableEffect(Unit) {
        onDispose {
            tabScrollStates.forEach { (tab, ss) -> InGameOverlay.menuTabScroll[tab.name] = ss.value }
        }
    }
    val featureScroll = androidx.compose.foundation.rememberScrollState()
    val scrollState = if (state.feature != null) featureScroll else tabScrollStates.getValue(state.tab)
    LaunchedEffect(state.feature) {
        if (state.feature != null) featureScroll.scrollTo(0)
    }
    // Provide the pane's scroll state to the settings widgets so the Fixes pane's
    // right-stick free-scroll (settingsScrollState / ControllerAutoScroll) drives the
    // pane the user is actually looking at. Per-control bring-into-view handles the
    // primary "keep selection on screen" via the nearest scrollable ancestor already.
    androidx.compose.runtime.CompositionLocalProvider(
        com.armsx2.ui.settings.LocalSettingsScrollState provides scrollState,
    ) {
        // The arrange view belongs to the first tab; leaving the tab closes it, keeping the order.
        LaunchedEffect(state.tab) { if (state.tab != EmulationMenuTab.Session) SessionOrder.finishArranging() }
        Column(
            modifier
                .onGloballyPositioned { SessionOrder.viewport = it.boundsInRoot() }
                // Swipe sideways for the next or previous tab, as well as tapping the rail.
                .swipeBetweenTabs { viewModel.cycleTab(it) }
                .verticalScroll(scrollState)
                .padding(bottom = 18.dp),
        ) {
            if (compact) CompactMenuTabs(state.tab, viewModel::selectTab)
            MenuHeader(compact, state.hardcore, state.richPresence, state.gameCRC, onOpenFriends, onPeek, viewModel::openFullSettings)
            HorizontalDivider(
                modifier = Modifier.padding(horizontal = 8.dp),
                color = MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
            )
            Column(
                Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 12.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                // Only the panes with rows that take a mark; the others would show a key to nothing.
                if (state.tab in listOf(EmulationMenuTab.Graphics, EmulationMenuTab.Fixes, EmulationMenuTab.Performance)) {
                    com.armsx2.ui.settings.OverrideLegend(inset = 4.dp)
                }
                when (state.tab) {
                    EmulationMenuTab.Session -> SessionPane(state, viewModel)
                    EmulationMenuTab.Graphics -> QuickDisplay(state, viewModel)
                    EmulationMenuTab.Fixes -> com.armsx2.ui.settings.QuickFixes(InGameOverlay.settingsState)
                    EmulationMenuTab.Performance -> QuickSpeed()
                    EmulationMenuTab.Controls -> QuickControls(state, viewModel)
                    EmulationMenuTab.Features -> FeaturesPane(state, viewModel)
                }
            }
        }
    }
}

@Composable
private fun CompactMenuTabs(selected: EmulationMenuTab, onSelect: (EmulationMenuTab) -> Unit) {
    // The strip scrolls itself to the selected tab, so it stays reachable on a narrow screen. Not
    // bringIntoView: the strip sits at the top of the page, which would be scrolled back up with it,
    // losing the place the page reopens at.
    val strip = rememberScrollState()
    val starts = remember { androidx.compose.runtime.mutableStateMapOf<EmulationMenuTab, Int>() }
    val selectedStart = starts[selected]
    LaunchedEffect(selected, selectedStart) {
        selectedStart?.let { runCatching { strip.animateScrollTo((it - 24).coerceAtLeast(0)) } }
    }
    Row(
        Modifier
            .fillMaxWidth()
            .horizontalScroll(strip)
            .padding(horizontal = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        EmulationMenuTab.entries.forEach { tab ->
            MenuTab(
                tab, tab == selected, onSelect,
                Modifier.onGloballyPositioned { starts[tab] = it.positionInParent().x.toInt() },
            )
        }
    }
}

@Composable
private fun MenuRail(
    selected: EmulationMenuTab,
    onSelect: (EmulationMenuTab) -> Unit,
) {
    Column(
        Modifier
            .fillMaxHeight()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 8.dp, vertical = 10.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        // Centred, not top-aligned: the rail fills the full height, so with the tabs pinned
        // to the top the column left a block of dead space at the bottom once the duplicate
        // All Settings shortcut was removed from under them. Centring keeps the group
        // balanced regardless of how many tabs there are, and still scrolls if it ever
        // outgrows the rail.
        verticalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterVertically),
    ) {
        EmulationMenuTab.entries.forEach { tab ->
            MenuRailTab(tab, tab == selected, onSelect)
        }
    }
}

@Composable
private fun MenuRailTab(tab: EmulationMenuTab, active: Boolean, onSelect: (EmulationMenuTab) -> Unit) {
    val bring = remember { BringIntoViewRequester() }
    val label = str(tab.titleKey)
    LaunchedEffect(active) { if (active) runCatching { bring.bringIntoView() } }
    Surface(
        onClick = { onSelect(tab) },
        modifier = Modifier.size(56.dp).bringIntoViewRequester(bring).semantics { contentDescription = label },
        shape = RoundedCornerShape(18.dp),
        color = if (active) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface.copy(alpha = 0.5f),
        border = BorderStroke(
            if (active) 2.dp else 1.dp,
            if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
        ),
    ) {
        Box(contentAlignment = Alignment.Center) {
            Text(
                text = tabGlyph(tab),
                fontSize = 23.sp,
                fontWeight = FontWeight.Bold,
                color = if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun MenuTab(
    tab: EmulationMenuTab,
    active: Boolean,
    onSelect: (EmulationMenuTab) -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        onClick = { onSelect(tab) },
        modifier = modifier
            .widthIn(min = 132.dp, max = 210.dp)
            .padding(vertical = 3.dp),
        shape = RoundedCornerShape(14.dp),
        color = if (active) MaterialTheme.colorScheme.primaryContainer
        else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.56f),
        border = BorderStroke(
            if (active) 1.5.dp else 1.dp,
            if (active) MaterialTheme.colorScheme.primary.copy(alpha = 0.72f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.32f),
        ),
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 11.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Surface(
                modifier = Modifier.size(30.dp),
                shape = RoundedCornerShape(9.dp),
                color = if (active) MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
                else MaterialTheme.colorScheme.surface.copy(alpha = 0.72f),
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Text(
                        text = tabGlyph(tab),
                        fontSize = 16.sp,
                        fontWeight = FontWeight.Bold,
                        color = if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
            Text(
                text = str(tab.titleKey),
                color = if (active) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant,
                style = MaterialTheme.typography.labelLarge,
                fontWeight = if (active) FontWeight.Bold else FontWeight.Medium,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

private fun tabGlyph(tab: EmulationMenuTab): String = when (tab) {
    EmulationMenuTab.Session -> "☰"
    EmulationMenuTab.Graphics -> "🖥️"
    EmulationMenuTab.Fixes -> "🔧"
    EmulationMenuTab.Performance -> "⚡"
    EmulationMenuTab.Controls -> "🎮"
    EmulationMenuTab.Features -> "▦"
}

@Composable
private fun MenuHeader(
    compact: Boolean,
    hardcore: Boolean,
    richPresence: String,
    gameCRC: String,
    onOpenFriends: () -> Unit,
    onPeek: () -> Unit,
    onSettings: () -> Unit,
) {
    val game = MainActivityRuntime.currentGame.value
    Row(
        Modifier.fillMaxWidth().padding(horizontal = if (compact) 12.dp else 16.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (game != null) {
            GameCoverArt(game, Modifier.width(if (compact) 38.dp else 44.dp).height(if (compact) 52.dp else 60.dp))
            Spacer(Modifier.width(11.dp))
        }
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    game?.title ?: "PlayStation 2",
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.Bold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.weight(1f, fill = false),
                )
                if (hardcore) {
                    Spacer(Modifier.width(8.dp))
                    HardcoreBadge()
                }
            }
            // Serial and CRC together: a PNACH is named <SERIAL>_<CRC>.pnach, so the two values
            // needed to name one should not live on separate screens.
            //
            // The live VM CRC is preferred but cannot be relied on: for ISO boots the core hands
            // ELFLoadingOnCPUThread an empty path, so UpdateELFInfo takes its failure branch and
            // leaves s_current_crc at 0 — the emulog shows the loader computing the real CRC and
            // the VM then reporting 00000000. When that happens, identify the image instead, which
            // is the same path the Info tab and the library's long-press sheet already take.
            val resolvedCRC by androidx.compose.runtime.produceState(gameCRC, gameCRC, game?.uri) {
                value = gameCRC.ifBlank {
                    game?.uri?.let { com.armsx2.DiscIdentity.resolve(it, game.serial) }.orEmpty()
                }
            }
            val identity = buildList {
                game?.extension?.takeIf { it.isNotBlank() }?.let(::add)
                game?.serial?.takeIf { it.isNotBlank() }?.let(::add)
                resolvedCRC.takeIf { it.isNotBlank() }?.let { add("CRC $it") }
            }.joinToString("  ·  ")
            if (identity.isNotBlank()) {
                Spacer(Modifier.height(2.dp))
                Text(
                    identity,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            // RetroAchievements rich presence — the live "what you're doing" line
            // (e.g. "Pooh & Piglet are in a Scaring Contest"). Restored from the old UI.
            if (richPresence.isNotBlank()) {
                Spacer(Modifier.height(2.dp))
                Text(
                    richPresence,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }

    }
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        // Clock + battery, same cluster as the library toolbar. Worth having here specifically:
        // this menu is what you open mid-session on a handheld, so it's exactly when you want to
        // know the time and how much charge is left. Not controllerFocusable — it's a readout.
        Spacer(Modifier.width(8.dp))
        com.armsx2.ui.common.LibraryStatusCluster(
            Modifier.align(Alignment.CenterVertically),
        )

        Spacer(Modifier.width(6.dp))
        val settingsLabel = str("action.allSettings")
        Surface(
            onClick = onSettings,
            modifier = Modifier.weight(1f).controllerFocusable("menu.allSettings", RoundedCornerShape(14.dp), onConfirm = onSettings)
                .semantics { contentDescription = settingsLabel },
            shape = RoundedCornerShape(14.dp),
            color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
        ) {
            Text(
                "⚙  $settingsLabel", Modifier.padding(horizontal = 10.dp, vertical = 11.dp),
                style = MaterialTheme.typography.labelLarge, maxLines = 1, overflow = TextOverflow.Ellipsis,
            )
        }

        // Hide the menu to see the game behind it, still paused, for text that leaves the screen
        // too quickly to read any other way.
        Spacer(Modifier.width(8.dp))
        val peekLabel = str("menu.peek")
        Surface(
            onClick = onPeek,
            modifier = Modifier
                .controllerFocusable("menu.peek", RoundedCornerShape(14.dp), onConfirm = onPeek)
                .semantics { contentDescription = peekLabel },
            shape = RoundedCornerShape(14.dp),
            color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
        ) {
            Box(Modifier.padding(horizontal = 11.dp, vertical = 9.dp)) {
                Text("👁", fontSize = 19.sp)
            }
        }

        // Friends, in the header where it is always visible, with the online count on it. Shown
        // even where Discord is not available: remote play hosting lives behind it too, and
        // hosting does not need Discord. The Discord parts inside hide themselves there.
        Spacer(Modifier.width(8.dp))
        Surface(
            onClick = onOpenFriends,
            modifier = Modifier.controllerFocusable(
                "menu.friends",
                RoundedCornerShape(14.dp),
                onConfirm = onOpenFriends,
            ),
            shape = RoundedCornerShape(14.dp),
            color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
        ) {
            Box(Modifier.padding(horizontal = 11.dp, vertical = 9.dp)) {
                com.armsx2.ui.friends.FriendsGlyphWithBadge(
                    color = MaterialTheme.colorScheme.onSurface,
                    glyphSize = 19.sp,
                )
            }
        }
    }
}

private const val CARD_SAVES = "card.saveSlots"
private const val CARD_SCREEN = "card.onScreen"

@Composable
private fun SessionPane(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val context = androidx.compose.ui.platform.LocalContext.current
    val restart = str("memcard.restart")
    val restartPrompt = str("pause.restart")
    val close = str("action.close")
    val closePrompt = str("hotkeys.confirmClose.title")
    val saveMessage = str("pause.closeSave")
    val loseMessage = str("pause.closeNoSave")
    val actions = listOf(
        MenuAction(str("action.resume"), str("action.play"), "▶", Success, key = "resume", action = viewModel::resume),
        MenuAction(
            str("action.fastForward"),
            if (MainActivityRuntime.fastForwardToggleActive) str("action.fastForward.on") else str("action.fastForward.detail"),
            "⏩",
            if (MainActivityRuntime.fastForwardToggleActive) Success else null,
            key = "fastForward",
        ) { MainActivityRuntime.instance?.toggleFastForward(); viewModel.resume() },
        MenuAction(close, "", "■", Danger, key = "close") {
            val auto = MainActivityRuntime.prefs.getBoolean("autoSaveOnExit", false) && !state.hardcore
            com.armsx2.ui.common.GlobalConfirm.ask(closePrompt, if (auto) saveMessage else loseMessage, close, destructive = true) {
                MainActivityRuntime.closeGame()
            }
        },
        // Best place to report graphics and slowness: the scene is still here to capture.
        MenuAction(str("bugreport.menu.title"), str("bugreport.menu.detail"), "⚑", null, key = "bugReport") {
            com.armsx2.ui.bugreport.BugReportFlow.openInGame(context)
        },
    ) + arcadeActions(viewModel) + listOf(
        MenuAction(str("action.swapDisc"), str("action.swapDisc.detail"), "⏏", null, key = "swapDisc", action = DiscSwap::open),
        MenuAction(restart, "", "↻", Danger, key = "restart") {
            com.armsx2.ui.common.GlobalConfirm.ask(restart, restartPrompt, restart, destructive = true) {
                MainActivityRuntime.restart()
            }
        },
    )
    val savesTitle = str("savestate.title.loadManage")
    val screenTitle = str("tab.overlay")
    // Load / Manage Saves right under the actions (below Close), above the long on-screen card.
    val order = SessionOrder.ordered(buildList {
        actions.forEach { action ->
            add(action.key)
            if (action.key == "close") {
                add(CARD_SAVES)
                add(CARD_SCREEN)
            }
        }
    })
    if (SessionOrder.arranging) {
        val labels = actions.associate { it.key to (it.glyph to it.title) } +
            mapOf(CARD_SAVES to ("↥" to savesTitle), CARD_SCREEN to ("▣" to screenTitle))
        SessionArrangeView(order, labels)
    } else {
        // Runs of actions stay one tight list; the cards sit between the runs, wherever the
        // player has put them.
        val byKey = actions.associateBy { it.key }
        val segments = buildList<Any> {
            var run = mutableListOf<MenuAction>()
            order.forEach { key ->
                val action = byKey[key]
                if (action != null) {
                    run.add(action)
                } else {
                    if (run.isNotEmpty()) { add(run); run = mutableListOf() }
                    add(key)
                }
            }
            if (run.isNotEmpty()) add(run)
        }
        segments.forEach { segment ->
            if (segment is List<*>) {
                @Suppress("UNCHECKED_CAST")
                val run = segment as List<MenuAction>
                androidx.compose.runtime.key("run:${run.first().key}") { ActionGrid(run) }
            } else {
                androidx.compose.runtime.key(segment) {
                    when (segment) {
                        CARD_SAVES -> QuickStates(state, viewModel)
                        CARD_SCREEN -> {
                            GameTools(state, viewModel)
                            OnScreenCard(state, viewModel)
                        }
                    }
                }
            }
        }
        // The controller's way in: holding a row is touch only.
        CompactAction(str("menu.arrange.title"), "⇅", Modifier.fillMaxWidth()) {
            SessionOrder.startArranging()
            com.armsx2.ui.settings.SettingsControllerNav.focusWhenRegistered(null, "pause.arrange.${order.first()}")
        }
    }
}

@Composable
private fun OnScreenCard(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    SectionCard(str("tab.overlay"), onTitleLongPress = { SessionOrder.startArranging() }) {
        // #357: the pause button replaced the settings cog, so it's front-and-centre here. This is
        // "tap to reveal", NOT show/hide: on = the glyph stays hidden until you tap its top-right
        // corner, which surfaces it. Either way that corner always opens this menu, so unlike the
        // old on/off toggle there's no setting here that can lock you out of it.
        MenuSwitchRow(str("pad.pauseTapToReveal.label"), TouchControls.pauseTapToReveal.value) {
            TouchControls.setPauseTapToReveal(it)
        }
        Spacer(Modifier.height(6.dp))
        // OSD mode selector — one control (Full / Minimal / Custom / Off) in place of the old
        // master + simple toggles, cycled here and by the "Cycle Perf Stats (OSD)" hotkey. Custom
        // = the detailed per-stat selection from All Settings > On-Screen.
        val osdModes = com.armsx2.ui.InGameOverlay.OsdMode.entries
        val osdModeIndex = osdModes.indexOf(com.armsx2.ui.InGameOverlay.osdMode.value).coerceAtLeast(0)
        MenuCycleRow(
            title = str("overlay.master.label"),
            valueLabel = com.armsx2.ui.InGameOverlay.osdModeLabel(osdModes[osdModeIndex]),
        ) { step ->
            // From the mode as it is now: a step can run before this card is composed again.
            val size = osdModes.size
            val now = osdModes.indexOf(com.armsx2.ui.InGameOverlay.osdMode.value).coerceAtLeast(0)
            com.armsx2.ui.InGameOverlay.setOsdMode(osdModes[((now + step) % size + size) % size])
        }
        Spacer(Modifier.height(6.dp))
        if (InGameOverlay.osdMode.value == InGameOverlay.OsdMode.Custom) {
            com.armsx2.ui.settings.CustomOverlayRows(InGameOverlay.settingsState)
        }
        if (InGameOverlay.osdMode.value == InGameOverlay.OsdMode.Off) return@SectionCard
        com.armsx2.ui.settings.IntSliderRow(
            label = str("overlay.osdSize.label"),
            value = state.settings.osd.osdScale,
            min = 50,
            max = 250,
            field = "osdScale",
            valueFormatter = { "$it%" },
            onChange = { size -> viewModel.updateSettings { it.copy(osd = it.osd.copy(osdScale = size)) } },
        )
        // OSD colour, cycled in place. Shares the palette with the All Settings picker rather
        // than carrying its own copy. Safe to add here: this card's rows are plain switches with
        // their own callbacks, and every control on this pane — grid rows included — now
        // registers its own id with the nav registry, so inserting a row cannot shift what any
        // other row does.
        val osdColorIndex = com.armsx2.ui.settings.OSD_COLORS
            .indexOf(state.settings.osd.osdColor).coerceAtLeast(0)
        MenuCycleRow(
            title = str("overlay.osdColor.label"),
            valueLabel = str(com.armsx2.ui.settings.OSD_COLOR_LABEL_KEYS[osdColorIndex]),
            field = "osdColor",
        ) { step ->
            viewModel.updateSettings { s ->
                val colors = com.armsx2.ui.settings.OSD_COLORS
                val now = colors.indexOf(s.osd.osdColor).coerceAtLeast(0)
                s.copy(osd = s.osd.copy(osdColor = colors[((now + step) % colors.size + colors.size) % colors.size]))
            }
        }
        // Where the stats block sits, cycled in place. In the quick menu and not only in All
        // Settings because the moment you want to move the OSD is the moment it is covering
        // something you are trying to read — which is mid-game, not in a settings screen.
        val osdPosIndex = com.armsx2.ui.settings.OSD_POSITIONS
            .indexOf(state.settings.osd.osdPosition).coerceAtLeast(0)
        MenuCycleRow(
            title = str("overlay.osdPosition.label"),
            valueLabel = str(com.armsx2.ui.settings.OSD_POSITION_LABEL_KEYS[osdPosIndex]),
            field = "osdPosition",
        ) { step ->
            viewModel.updateSettings { s ->
                val positions = com.armsx2.ui.settings.OSD_POSITIONS
                val now = positions.indexOf(s.osd.osdPosition).coerceAtLeast(0)
                s.copy(osd = s.osd.copy(osdPosition = positions[((now + step) % positions.size + positions.size) % positions.size]))
            }
        }
        // Which edge this very panel docks to. Cycling it while the panel is open moves the
        // panel under your thumb, which is the only way to judge the choice. PS2 Mode's menu
        // docks to no edge, so it leaves the row out.
        com.armsx2.ui.settings.RegularUiOnly {
            val menuSide by com.armsx2.ui.QuickMenuSide.left
            MenuCycleRow(
                title = str("overlay.quickMenuSide.label"),
                valueLabel = str(if (menuSide) "overlay.quickMenuSide.left" else "overlay.quickMenuSide.right"),
            ) { _ -> com.armsx2.ui.QuickMenuSide.set(!com.armsx2.ui.QuickMenuSide.left.value) }
        }
    }
}

@Composable
private fun GameTools(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val settings = state.settings
    com.armsx2.ui.settings.OverrideLegend(inset = 4.dp)
    SectionCard(str("pause.tools")) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            CompactAction(str("memcard.title"), "▤", Modifier.weight(1f), viewModel::openMemcard)
            CompactAction(str("patches.dialog.patchesAndCheats"), "✦", Modifier.weight(1f), viewModel::openPatches)
        }
        Spacer(Modifier.height(6.dp))
        // Volume and Mute: the same two settings as All Settings › Audio. Both apply instantly
        // (applyTo's direct setters).
        com.armsx2.ui.settings.IntSliderRow(
            label = str("audio.volume.label"),
            value = settings.audio.audioVolume.coerceIn(0, 150),
            min = 0,
            max = 150,
            valueFormatter = { "$it%" },
            field = "audioVolume",
            onChange = viewModel::setVolume,
        )
        MenuSwitchRow(str("audio.mute.label"), settings.audio.audioMuted, field = "audioMuted") {
            viewModel.updateSettings { current -> current.copy(audio = current.audio.copy(audioMuted = it)) }
        }
        MenuSwitchRow(
            if (state.hardcore) str("patches.cheats.labelHardcore") else str("patches.cheats.label"),
            settings.emuCore.enableCheats && !state.hardcore,
            enabled = !state.hardcore,
            field = "enableCheats",
        ) {
            viewModel.updateSettings { current -> current.copy(emuCore = current.emuCore.copy(enableCheats = it)) }
        }
        MenuSwitchRow(str("patches.widescreen.label"), settings.emuCore.enableWideScreenPatches, field = "enableWideScreenPatches") {
            viewModel.updateSettings { current -> current.copy(emuCore = current.emuCore.copy(enableWideScreenPatches = it)) }
        }
        MenuSwitchRow(str("patches.noInterlacing.label"), settings.emuCore.enableNoInterlacingPatches, field = "enableNoInterlacingPatches") {
            viewModel.updateSettings { current -> current.copy(emuCore = current.emuCore.copy(enableNoInterlacingPatches = it)) }
        }
    }
}

@Composable
internal fun AchievementsPane(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    // RetroAchievements on or off, saved in the menu's scope: for this game when one is running,
    // which is the point -- it can be off globally and on for the games you want it in. The core
    // starts or stops it live (Achievements::UpdateSettings), no restart.
    MenuSwitchRow(
        str(if (com.armsx2.ui.InGameOverlay.settingsScope.value == com.armsx2.config.SettingsScope.Game)
            "ra.enable.thisGame" else "ra.enable.label"),
        state.settings.emuCore.achievements.enabled,
        field = "achievementsEnabled",
    ) { on -> viewModel.updateSettings { it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(enabled = on))) } }
    Spacer(Modifier.height(4.dp))
    MenuSwitchRow(
        str("ra.options.unlockNotifications"),
        state.settings.emuCore.achievements.notifications,
        field = "achievementsNotifications",
    ) { on ->
        viewModel.updateSettings { it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(notifications = on))) }
    }
    // Gateway to the full RetroAchievements screen (unlock list + presentation options).
    CompactAction(str("ra.viewAchievements"), "★", Modifier.fillMaxWidth(), viewModel::openAchievements)
    Spacer(Modifier.height(4.dp))
    SectionCard("RetroAchievements") {
        // Signed-in account: avatar + name + both point totals (hardcore / softcore).
        if (state.raUserName.isNotBlank()) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                if (state.raAvatarUrl.isNotBlank()) {
                    AsyncImage(
                        state.raAvatarUrl,
                        state.raUserName,
                        Modifier.size(46.dp).clip(CircleShape),
                        contentScale = ContentScale.Crop,
                    )
                    Spacer(Modifier.width(12.dp))
                }
                Column(Modifier.weight(1f)) {
                    Text(
                        state.raUserName,
                        style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onSurface,
                    )
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(
                            "${state.raScore} HC",
                            style = MaterialTheme.typography.bodySmall,
                            color = com.armsx2.ui.theme.Danger,
                        )
                        Text(
                            "  ·  ${state.raSoftcoreScore} SC",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        val retroPoints = com.armsx2.RaLibrary.retroPoints.longValue
                        LaunchedEffect(Unit) { com.armsx2.RaLibrary.refreshRetroPoints() }
                        if (retroPoints >= 0) {
                            Text(
                                "  ·  $retroPoints RetroPoints",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurface,
                            )
                        }
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
        }
        Text(
            state.achievementSummary,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(Modifier.height(8.dp))
        MenuSwitchRow(
            str(if (state.hardcore) "ra.mode.hardcore" else "ra.mode.casual"),
            state.hardcore,
            enabled = state.hardcore || (state.raUserName.isNotBlank() && state.settings.emuCore.achievements.enabled),
            onCheckedChange = { viewModel.requestToggleHardcore() },
        )
    }
    // Inline unlock list, right below the hardcore toggle — no need to open the full
    // screen (it's still available via the button above). A game with bonus sets shows one set
    // at a time under its own tab, the game's own first, as the full screen does.
    val subsets = state.achievementSubsets
    var subset by rememberSaveable(subsets.joinToString { it.id.toString() }) { mutableStateOf(subsets.firstOrNull()?.id ?: 0) }
    if (subsets.size > 1) {
        Spacer(Modifier.height(4.dp))
        HorizontalOptionRow(
            options = subsets.map { it.id to it.title.ifBlank { str("ra.subset.base") } },
            selected = subset,
            keyPrefix = str("ra.title"),
            onSelect = { subset = it },
        )
        Spacer(Modifier.height(4.dp))
    }
    val shown = if (subsets.size > 1) state.achievements.filter { it.subsetId == subset } else state.achievements
    shown.forEach { item -> InGameAchievementRow(item) }
}

@Composable
private fun InGameAchievementRow(item: AchievementItem) {
    Surface(
        Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(14.dp),
        color = if (item.unlocked) MaterialTheme.colorScheme.primaryContainer
        else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.42f),
        border = BorderStroke(
            1.dp,
            if (item.unlocked) MaterialTheme.colorScheme.primary.copy(alpha = 0.5f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.3f),
        ),
    ) {
        Row(Modifier.padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
            if (item.iconUrl.isNotBlank()) {
                AsyncImage(
                    item.iconUrl,
                    item.title,
                    Modifier.size(40.dp).clip(RoundedCornerShape(9.dp)),
                    contentScale = ContentScale.Crop,
                )
            } else {
                Box(
                    Modifier.size(40.dp).clip(RoundedCornerShape(9.dp))
                        .background(MaterialTheme.colorScheme.surface),
                    contentAlignment = Alignment.Center,
                ) { Text(if (item.unlocked) "★" else "☆") }
            }
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(item.title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(item.description, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
                if (item.progress.isNotBlank()) {
                    Text(item.progress, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
                }
            }
            Spacer(Modifier.width(8.dp))
            // Flag missables in-game — the actionable warning while you're actually playing.
            // Progression/Win badges are left to the full achievements screen to avoid clutter here.
            if (item.type == 1) {
                StatusChip(str("ra.typeChip.missable"), Color(0xFFF5A623))
                Spacer(Modifier.width(8.dp))
            }
            Text(
                "${item.points}",
                style = MaterialTheme.typography.labelMedium,
                color = if (item.unlocked) Success else MaterialTheme.colorScheme.onSurfaceVariant,
                fontWeight = FontWeight.Bold,
            )
        }
    }
}

@Composable
private fun HardcoreBadge() {
    // Firebrick red to match the old UI's hardcore pill (theme Danger reads pink here).
    Surface(shape = RoundedCornerShape(6.dp), color = Color(0xFFB22222)) {
        Text(
            "HC",
            modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp),
            color = Color.White,
            style = MaterialTheme.typography.labelSmall,
            fontWeight = FontWeight.Bold,
        )
    }
}

/**
 * The arcade cabinet's own buttons, while an arcade game runs: coins, Service and the Test switch.
 * Each goes back to the game, which only sees a press it is running for.
 */
@Composable
private fun arcadeActions(viewModel: EmulationMenuViewModel): List<MenuAction> {
    if (com.armsx2.arcade.Arcade.sessionMode.intValue < 0) return emptyList()
    return listOf(
        MenuAction(str("arcade.coin.p1"), str("arcade.coin.p1.detail"), "¢", null, key = "arcadeCoin1") {
            com.armsx2.arcade.Arcade.insertCoin(0)
            viewModel.resume()
        },
        MenuAction(str("arcade.coin.p2"), str("arcade.coin.p2.detail"), "¢", null, key = "arcadeCoin2") {
            com.armsx2.arcade.Arcade.insertCoin(1)
            viewModel.resume()
        },
        MenuAction(str("arcade.service"), str("arcade.service.detail"), "✚", null, key = "arcadeService") {
            viewModel.resume()
            com.armsx2.arcade.Arcade.pressService()
        },
        MenuAction(str("arcade.test"), str("arcade.test.detail"), "⚙", null, key = "arcadeTest") {
            com.armsx2.arcade.Arcade.toggleTest()
            viewModel.resume()
        },
    ) + (
        // The cabinet's card reader, for a game that has one: the cards panel, over the menu.
        if (com.armsx2.arcade.ArcadeCards.info() == null) emptyList()
        else listOf(MenuAction(str("arcade.cards"), str("arcade.cards.detail"), "▭", null, key = "arcadeCards") {
            com.armsx2.arcade.ArcadeCards.open.value = true
        })
    )
}

private data class MenuAction(
    val title: String,
    val detail: String,
    val glyph: String,
    val accent: Color?,
    // Stable across languages and orderings: the saved tab order and the pad's ids use it.
    val key: String = title,
    val action: () -> Unit,
)

@OptIn(androidx.compose.foundation.ExperimentalFoundationApi::class)
@Composable
private fun ActionGrid(actions: List<MenuAction>) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        actions.forEach { a ->
            androidx.compose.runtime.key(a.key) {
                com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("pause.action.${a.key}", a.title, sub = a.detail.takeIf { it.length <= 32 }, description = a.detail) { a.action() })
            }
        }
        return
    }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        actions.forEach { item -> androidx.compose.runtime.key(item.key) {
            // By key, not position: the player can reorder this tab.
            val id = "pause.action.${item.key}"
            // The registry is the ONE source of truth for which row is selected. The tint used
            // to come from a separate index in the view model that advanced only when a row was
            // ACTIVATED, while the D-pad moved the registry — so the menu drew one selection and
            // moved another, and the row you were pointing at was never the one lit up.
            val active = com.armsx2.ui.settings.SettingsControllerNav.isSelected(id)
            Surface(
                modifier = Modifier
                    .fillMaxWidth()
                    .controllerFocusable(id, onConfirm = item.action)
                    .clip(RoundedCornerShape(16.dp))
                    .combinedClickable(
                        onClick = item.action,
                        onLongClick = { SessionOrder.startArranging() },
                    ),
                shape = RoundedCornerShape(16.dp),
                color = if (active) MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
                else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.48f),
                border = BorderStroke(
                    1.dp,
                    if (active) MaterialTheme.colorScheme.primary.copy(alpha = 0.72f)
                    else MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
                ),
            ) {
                Row(Modifier.padding(horizontal = 13.dp, vertical = 11.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        item.glyph,
                        color = item.accent ?: MaterialTheme.colorScheme.primary,
                        fontSize = 19.sp,
                        fontWeight = FontWeight.Bold,
                        modifier = Modifier.width(30.dp),
                    )
                    Column(Modifier.weight(1f)) {
                        Text(item.title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                        if (item.detail.isNotBlank() && item.key != "fastForward") {
                            Text(
                                item.detail,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (item.key == "fastForward") FastForwardSelector()
                }
            }
        } }
    }
}

/** One disc of the game in the chooser: its cover, its number and its file. */
@Composable
private fun DiscChoiceRow(game: com.armsx2.GameInfo, id: String) {
    val inDrive = DiscSwap.inDrive(game)
    val selected = com.armsx2.ui.settings.SettingsControllerNav.isSelected(id)
    val choose = { DiscSwap.choose(game) }
    Surface(
        onClick = choose,
        modifier = Modifier.fillMaxWidth().controllerFocusable(id, RoundedCornerShape(16.dp), onConfirm = choose),
        shape = RoundedCornerShape(16.dp),
        color = if (selected) MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
        else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.48f),
        border = BorderStroke(
            1.dp,
            if (selected || inDrive) MaterialTheme.colorScheme.primary.copy(alpha = 0.72f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
        ),
    ) {
        Row(Modifier.padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
            GameCoverArt(game, Modifier.width(38.dp).height(52.dp))
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                val file = game.fileName.orEmpty()
                Text(
                    DiscSwap.label(game),
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    file,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (inDrive) {
                Spacer(Modifier.width(8.dp))
                com.armsx2.ui.common.StatusChip(str("swapDisc.inDrive"))
            }
        }
    }
}

/** The file browser, for a disc that is not in the library or not named like the others. */
@Composable
private fun DiscChoiceBrowse() {
    val id = "menu.disc.browse"
    val selected = com.armsx2.ui.settings.SettingsControllerNav.isSelected(id)
    Surface(
        onClick = DiscSwap::browse,
        modifier = Modifier.fillMaxWidth().controllerFocusable(id, RoundedCornerShape(16.dp), onConfirm = DiscSwap::browse),
        shape = RoundedCornerShape(16.dp),
        color = if (selected) MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
        else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.48f),
        border = BorderStroke(
            1.dp,
            if (selected) MaterialTheme.colorScheme.primary.copy(alpha = 0.72f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
        ),
    ) {
        Row(Modifier.padding(horizontal = 13.dp, vertical = 13.dp), verticalAlignment = Alignment.CenterVertically) {
            Text("📁", fontSize = 19.sp, modifier = Modifier.width(30.dp))
            Text(str("swapDisc.browse"), style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
        }
    }
}

/** The first tab as a plain list of its rows, for putting them in order: drag a row (hold it,
 *  or grab its handle), or with a controller pick one up with A, move it and put it down with A.
 *  B puts a picked-up row back, and otherwise closes the view, keeping the order. */
@Composable
private fun SessionArrangeView(order: List<String>, labels: Map<String, Pair<String, String>>) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(str("menu.arrange.title"), style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
        Text(
            str("menu.arrange.hint"),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            CompactAction(str("common.done"), "✓", Modifier.weight(1f)) {
                val first = order.firstOrNull()
                SessionOrder.finishArranging()
                if (first != null) com.armsx2.ui.settings.SettingsControllerNav.focusWhenRegistered(null, "pause.action.$first")
            }
            CompactAction(str("menu.arrange.reset"), "↺", Modifier.weight(1f)) { SessionOrder.resetOrder() }
        }
        order.forEach { key ->
            androidx.compose.runtime.key(key) {
                val (glyph, title) = labels[key] ?: ("•" to key)
                ArrangeRow(key, glyph, title)
            }
        }
    }
}

@Composable
private fun ArrangeRow(key: String, glyph: String, title: String) {
    val lifted = SessionOrder.lifted == key
    val id = "pause.arrange.$key"
    val selected = com.armsx2.ui.settings.SettingsControllerNav.isSelected(id)
    val scroll = com.armsx2.ui.settings.LocalSettingsScrollState.current
    val scope = rememberCoroutineScope()
    val bring = remember { BringIntoViewRequester() }
    // A row moved with the controller stays in sight as it goes past the fold. Not a dragged one:
    // scrolling the list under the finger would move the row again, and again.
    val index = SessionOrder.indexOf(key)
    LaunchedEffect(lifted, index) { if (lifted && SessionOrder.movedByPad) runCatching { bring.bringIntoView() } }

    // The row's top in root coordinates, unclipped: boundsInRoot is cut to the visible part of the
    // list, so a row partly scrolled out reported the wrong top and a drag on it jumped.
    val rowTop = remember { FloatArray(1) }
    val drag = Modifier.pointerInput(key) {
        val handleWidth = 52.dp.toPx()
        val edge = 44.dp.toPx()
        val stepPx = 7.dp.toPx()
        awaitEachGesture {
            val down = awaitFirstDown(requireUnconsumed = false)
            // One gesture per touch. On the handle the row moves as soon as it is dragged; on the rest
            // of the row only after a hold, so a plain drag there still scrolls the list.
            val start = (
                if (down.position.x >= size.width - handleWidth) {
                    awaitTouchSlopOrCancellation(down.id) { change, _ -> change.consume() }
                } else {
                    awaitLongPressOrCancellation(down.id)
                }
                ) ?: return@awaitEachGesture
            var fingerY = rowTop[0] + start.position.y
            fun place() {
                val others = SessionOrder.arrangedKeys().filter { it != key }
                val target = others.count { k -> (SessionOrder.rowBounds[k]?.center?.y ?: Float.MAX_VALUE) < fingerY }
                SessionOrder.moveTo(key, target)
            }
            SessionOrder.lift(key)
            // Near the top or bottom of the visible part of the tab, scroll it, so a row can be taken
            // past the fold.
            val edgeScroll = scope.launch(Dispatchers.Main) {
                while (true) {
                    val view = SessionOrder.viewport
                    if (scroll != null && view != null) {
                        val step = when {
                            fingerY < view.top + edge -> -stepPx
                            fingerY > view.bottom - edge -> stepPx
                            else -> 0f
                        }
                        if (step != 0f && scroll.dispatchRawDelta(step) != 0f) place()
                    }
                    delay(16)
                }
            }
            try {
                place()
                drag(start.id) { change ->
                    change.consume()
                    fingerY = rowTop[0] + change.position.y
                    place()
                }
            } finally {
                edgeScroll.cancel()
                SessionOrder.drop()
            }
        }
    }
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .bringIntoViewRequester(bring)
            .onGloballyPositioned {
                val p = it.positionInRoot()
                rowTop[0] = p.y
                SessionOrder.rowBounds[key] = androidx.compose.ui.geometry.Rect(p, it.size.toSize())
            }
            .controllerFocusable(id, onConfirm = {
                if (SessionOrder.lifted == key) SessionOrder.drop() else SessionOrder.lift(key)
            })
            .then(drag),
        shape = RoundedCornerShape(16.dp),
        color = when {
            lifted -> MaterialTheme.colorScheme.primary.copy(alpha = 0.2f)
            selected -> MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
            else -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.48f)
        },
        border = BorderStroke(
            if (lifted) 2.dp else 1.dp,
            if (lifted || selected) MaterialTheme.colorScheme.primary.copy(alpha = if (lifted) 1f else 0.72f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
        ),
        shadowElevation = if (lifted) 10.dp else 0.dp,
    ) {
        Row(Modifier.padding(horizontal = 13.dp, vertical = 11.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(
                glyph,
                color = MaterialTheme.colorScheme.primary,
                fontSize = 19.sp,
                fontWeight = FontWeight.Bold,
                modifier = Modifier.width(30.dp),
            )
            Text(
                title,
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            // The handle: the row's drag above treats a touch on this end as a grab at once.
            Box(Modifier.size(40.dp), contentAlignment = Alignment.Center) {
                Text("≡", color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 22.sp, fontWeight = FontWeight.Bold)
            }
        }
    }
}

@Composable
internal fun SectionCard(
    title: String,
    field: String? = null,
    // Holding the title, where the card can be moved (the first tab's cards).
    onTitleLongPress: (() -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    // PS2 Mode: the card's rows join the list they are in.
    if (com.armsx2.ui.ps2.LocalPs2Collector.current != null) {
        Column { content() }
        return
    }
    val tint = com.armsx2.ui.settings.rowTint(field, fillAlpha = 0.42f, outlineAlpha = 0.34f)
    val latestLongPress by androidx.compose.runtime.rememberUpdatedState(onTitleLongPress)
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(17.dp),
        color = tint.container,
        border = BorderStroke(1.dp, tint.border),
    ) {
        Column(Modifier.padding(13.dp)) {
            Text(
                title,
                modifier = Modifier
                    .overrideMarker(tint, MaterialTheme.typography.titleSmall.lineHeight)
                    .then(
                        if (onTitleLongPress == null) Modifier
                        else Modifier.fillMaxWidth().pointerInput(Unit) {
                            detectTapGestures(onLongPress = { latestLongPress?.invoke() })
                        },
                    ),
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.Bold,
            )
            Spacer(Modifier.height(8.dp))
            content()
        }
    }
}

@Composable
internal fun <T> HorizontalOptions(
    title: String,
    options: List<Pair<T, String>>,
    selected: T,
    onSelect: (T) -> Unit,
    field: String? = null,
    description: String? = null,
) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val labels = options.map { it.second }
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                "pause.options.$title", title,
                com.armsx2.ui.ps2.Ps2Editor.Choice(labels, { options.indexOfFirst { it.first == selected }.coerceAtLeast(0) }) { i -> options.getOrNull(i)?.let { onSelect(it.first) } },
                { options.firstOrNull { it.first == selected }?.second.orEmpty() },
            ),
        )
        return
    }
    SectionCard(title, field) {
        HorizontalOptionRow(options, selected, keyPrefix = title, onSelect = onSelect)
        if (description != null) {
            Spacer(Modifier.height(6.dp))
            Text(
                description,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 3,
            )
        }
    }
}

// Free-choice framerate slider (20–120 Hz) instead of a couple of fixed chips.
// The default (59.94 / 50) is kept exactly, and the 60/50 stops snap back to
// those exact PS2 rates (canonicalFramerate) so the true default is always
// recoverable; every other stop is whole Hz for easy targets (72/90/120).
@Composable
internal fun FramerateSlider(title: String, value: Float, onValue: (Float) -> Unit, field: String? = null) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val fmt = { v: Float -> if (v % 1f == 0f) "${v.toInt()} Hz" else "%.2f Hz".format(v) }
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                "pause.framerate.$title", title,
                com.armsx2.ui.ps2.Ps2Editor.Range(20f, 120f, 1f, { value }, { v -> onValue(canonicalFramerate(Math.round(v))) }) { fmt(canonicalFramerate(Math.round(it))) },
                { fmt(value) },
            ),
        )
        return
    }
    SectionCard(title, field) {
        Column(
            Modifier.fillMaxWidth().controllerFocusable(
                "pause.framerate.$title",
                onLeft = { onValue(canonicalFramerate((Math.round(value) - 1).coerceAtLeast(20))) },
                onRight = { onValue(canonicalFramerate((Math.round(value) + 1).coerceAtMost(120))) },
            ),
        ) {
            val label = if (value % 1f == 0f) "${value.toInt()} Hz" else "%.2f Hz".format(value)
            // Typed in Hz: a whole number goes through the same stops as the slider (60 is 59.94),
            // anything else is kept as typed.
            com.armsx2.ui.settings.TypeableSliderValue(label) { typed ->
                com.armsx2.ui.settings.firstNumberIn(typed)?.toFloat()?.coerceIn(20f, 120f)?.let { hz ->
                    onValue(if (hz % 1f == 0f) canonicalFramerate(hz.toInt()) else hz)
                }
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                com.armsx2.ui.settings.SliderStepArrow(
                    com.armsx2.ui.settings.SLIDER_DOWN_GLYPH, str("common.decrease"), enabled = value > 20f,
                ) { onValue(canonicalFramerate((Math.round(value) - 1).coerceAtLeast(20))) }
                // The settings screen's slider, so a tap on the track moves nothing here either.
                com.armsx2.ui.settings.DiscreteSlider(
                    value = Math.round(value.coerceIn(20f, 120f)),
                    min = 20,
                    max = 120,
                    onChange = { onValue(canonicalFramerate(it)) },
                    modifier = Modifier.weight(1f),
                )
                com.armsx2.ui.settings.SliderStepArrow(
                    com.armsx2.ui.settings.SLIDER_UP_GLYPH, str("common.increase"), enabled = value < 120f,
                ) { onValue(canonicalFramerate((Math.round(value) + 1).coerceAtMost(120))) }
            }
        }
    }
}

// The PS2's true NTSC/PAL rates are 59.94/50.00 Hz; the integer slider stops at
// 60/50 map back to those exact defaults so the canonical rate stays recoverable
// (dragging otherwise snaps to whole Hz and loses 59.94 forever).
internal fun canonicalFramerate(hz: Int): Float = when (hz) {
    60 -> 59.94f
    50 -> 50.00f
    else -> hz.toFloat()
}

@Composable
internal fun <T> HorizontalOptionRow(
    options: List<Pair<T, String>>,
    selected: T,
    keyPrefix: String,
    onSelect: (T) -> Unit,
) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val labels = options.map { it.second }
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                "pause.row.$keyPrefix", keyPrefix,
                com.armsx2.ui.ps2.Ps2Editor.Choice(labels, { options.indexOfFirst { it.first == selected }.coerceAtLeast(0) }) { i -> options.getOrNull(i)?.let { onSelect(it.first) } },
                { options.firstOrNull { it.first == selected }?.second.orEmpty() },
            ),
        )
        return
    }
    Row(
        Modifier
            .fillMaxWidth()
            .bleedHorizontal(13.dp)
            .horizontalScroll(rememberScrollState())
            .padding(horizontal = 13.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        options.forEach { (value, label) ->
            OptionChip(label, selected == value, controllerId = "pause.$keyPrefix.$label") { onSelect(value) }
        }
    }
}

@Composable
internal fun OptionChip(label: String, selected: Boolean, controllerId: String? = null, onClick: () -> Unit) {
    Surface(
        onClick = onClick,
        modifier = Modifier.controllerFocusable(controllerId, RoundedCornerShape(12.dp), onConfirm = onClick),
        shape = RoundedCornerShape(12.dp),
        color = if (selected) MaterialTheme.colorScheme.primary.copy(alpha = 0.17f)
        else MaterialTheme.colorScheme.surface,
        border = BorderStroke(
            1.dp,
            if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline.copy(alpha = 0.38f),
        ),
    ) {
        Text(
            label,
            modifier = Modifier.padding(horizontal = 13.dp, vertical = 9.dp),
            color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
            style = MaterialTheme.typography.labelLarge,
            fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
            maxLines = 2,
        )
    }
}

@Composable
internal fun MenuSwitchRow(
    title: String,
    checked: Boolean,
    enabled: Boolean = true,
    description: String? = null,
    field: String? = null,
    onCheckedChange: (Boolean) -> Unit,
) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val (on, off) = com.armsx2.ui.ps2.ps2OnOff()
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                "pause.switch.$title", title,
                com.armsx2.ui.ps2.Ps2Editor.Toggle({ checked }) { if (enabled) onCheckedChange(it) },
                { if (checked) on else off },
                description = description,
            ),
        )
        return
    }
    val tint = com.armsx2.ui.settings.rowTint(field, fillAlpha = if (enabled) 0.42f else 0.24f, outlineAlpha = 0.34f)
    Surface(
        onClick = { if (enabled) onCheckedChange(!checked) },
        modifier = Modifier
            .fillMaxWidth()
            .controllerFocusable(
                "pause.switch.$title",
                onConfirm = { if (enabled) onCheckedChange(!checked) },
            ),
        enabled = enabled,
        shape = RoundedCornerShape(16.dp),
        color = tint.container,
        border = BorderStroke(1.dp, tint.border),
    ) {
        Row(
            Modifier.padding(horizontal = 13.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(Modifier.weight(1f)) {
                Text(
                    title,
                    modifier = Modifier.overrideMarker(tint, MaterialTheme.typography.titleSmall.lineHeight),
                    style = MaterialTheme.typography.titleSmall,
                    color = if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 2,
                )
                if (description != null) {
                    Text(
                        description,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 3,
                    )
                }
            }
            Spacer(Modifier.width(10.dp))
            Switch(checked = checked, onCheckedChange = if (enabled) onCheckedChange else null)
        }
    }
}

/** Label + current value, cycled in place: tap/confirm and Right advance, Left steps back.
 *  The compact menu has no picker of its own and a segmented control doesn't fit its width,
 *  so multi-option settings cycle rather than expand. */
@Composable
internal fun MenuCycleRow(
    title: String,
    valueLabel: String,
    field: String? = null,
    onStep: (Int) -> Unit,
) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        // The value read as it is now, not as it was when the row was handed over: PS2 Mode keeps
        // the node a step began on while the row is being stepped, and showed its first value
        // until Cross closed it. The step is the latest one for the same reason: the first one's
        // value went with it, so each step went from there (the OSD row only ever reached the
        // modes either side of the one it began on).
        val latest = androidx.compose.runtime.rememberUpdatedState(valueLabel)
        val latestStep = androidx.compose.runtime.rememberUpdatedState(onStep)
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting("pause.cycle.$title", title, com.armsx2.ui.ps2.Ps2Editor.Step { latestStep.value(it) }, { latest.value }),
        )
        return
    }
    val tint = com.armsx2.ui.settings.rowTint(field, fillAlpha = 0.42f, outlineAlpha = 0.34f)
    Surface(
        onClick = { onStep(1) },
        modifier = Modifier
            .fillMaxWidth()
            .controllerFocusable(
                "pause.cycle.$title",
                onConfirm = { onStep(1) },
                onLeft = { onStep(-1) },
                onRight = { onStep(1) },
            ),
        shape = RoundedCornerShape(16.dp),
        color = tint.container,
        border = BorderStroke(1.dp, tint.border),
    ) {
        Row(
            Modifier.padding(horizontal = 13.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                title,
                modifier = Modifier.weight(1f).overrideMarker(tint, MaterialTheme.typography.titleSmall.lineHeight),
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 2,
            )
            Spacer(Modifier.width(10.dp))
            Text(
                valueLabel,
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.primary,
            )
        }
    }
}

@Composable
internal fun CompactAction(title: String, glyph: String, modifier: Modifier, onClick: () -> Unit) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("pause.compact.$title", title) { onClick() })
        return
    }
    Surface(
        onClick = onClick,
        modifier = modifier.controllerFocusable("pause.compact.$title", onConfirm = onClick),
        shape = RoundedCornerShape(14.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.42f)),
    ) {
        Row(
            Modifier.padding(horizontal = 12.dp, vertical = 11.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(glyph, color = MaterialTheme.colorScheme.primary, fontWeight = FontWeight.Bold)
            Text(title, style = MaterialTheme.typography.labelLarge, maxLines = 2)
        }
    }
}

private fun Modifier.bleedHorizontal(edge: androidx.compose.ui.unit.Dp): Modifier = layout { measurable, constraints ->
    val edgePx = edge.roundToPx()
    val expandedMin = (constraints.minWidth + edgePx * 2).coerceAtMost(constraints.maxWidth + edgePx * 2)
    val expandedMax = constraints.maxWidth + edgePx * 2
    val placeable = measurable.measure(
        constraints.copy(
            minWidth = expandedMin,
            maxWidth = expandedMax,
        ),
    )
    layout(constraints.maxWidth, placeable.height) {
        placeable.placeRelative(-edgePx, 0)
    }
}

/**
 * One of the quick menu's tabs, for PS2 Mode's in-game menu: composed out of sight while its list is
 * open, its rows handed over (see com.armsx2.ui.ps2.Ps2Collector), so it does what this menu does.
 */
@Composable
internal fun Ps2PauseTab(tab: EmulationMenuTab, viewModel: EmulationMenuViewModel) {
    val state = viewModel.state.value.copy(settings = InGameOverlay.settingsState.value)
    Column {
        when (tab) {
            EmulationMenuTab.Session -> {
                OnScreenCard(state, viewModel)
            }
            EmulationMenuTab.Graphics -> QuickDisplay(state, viewModel)
            EmulationMenuTab.Fixes -> com.armsx2.ui.settings.QuickFixes(InGameOverlay.settingsState)
            EmulationMenuTab.Performance -> QuickSpeed()
            EmulationMenuTab.Controls -> QuickControls(state, viewModel)
            EmulationMenuTab.Features -> FeaturesPane(state, viewModel)
        }
    }
}

/** The arcade cabinet's buttons (coins, Service, Test) as PS2 Mode items, for an arcade game. */
@Composable
internal fun ps2ArcadeActions(viewModel: EmulationMenuViewModel): List<com.armsx2.ui.ps2.Ps2Node> =
    arcadeActions(viewModel).filter { it.key != "arcadeCards" }.map { a -> com.armsx2.ui.ps2.Ps2Node.Action("pause.action.${a.key}", a.title, description = a.detail) { a.action() } }
