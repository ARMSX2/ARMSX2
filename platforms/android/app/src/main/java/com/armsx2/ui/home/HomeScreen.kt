package com.armsx2.ui.home

import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.foundation.layout.heightIn
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.runtime.rememberCoroutineScope
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.clickable
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyGridScope
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.itemsIndexed
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import com.armsx2.CoverArtStyle
import com.armsx2.EnglishTitles
import com.armsx2.GridLabels
import com.armsx2.R
import com.armsx2.ui.theme.ToolbarPositionPreferences
import com.armsx2.ui.theme.LibraryChromePreferences
import androidx.compose.ui.layout.layout
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.viewmodel.compose.viewModel
import coil.compose.AsyncImage
import coil.compose.SubcomposeAsyncImage
import coil.request.ImageRequest
import coil.size.Precision
import com.armsx2.CustomCovers
import com.armsx2.GameInfo
import com.armsx2.GamePlatform
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.common.ArmsBackdrop
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.EmptyState
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.common.SearchField
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.common.StatusChip
import com.armsx2.ui.settings.controllerFocusable
import kotlin.math.abs

/** How far the bottom toolbar (and the search pinned above it) stands off the bottom edge. */
private val BottomBarLift = 12.dp

private val LocalCustomCoverMap = staticCompositionLocalOf<Map<String, java.io.File>> { emptyMap() }

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HomeScreen(
    onOpenMenu: () -> Unit,
    onOpenGameSettings: (GameInfo) -> Unit,
    modifier: Modifier = Modifier,
    viewModel: HomeViewModel = viewModel(),
) {
    val state = viewModel.state.value
    val directories = MainActivityRuntime.romsDirs.value
    val nativeReady = MainActivityRuntime.nativeReady.value
    val context = LocalContext.current
    val coverVersion = CustomCovers.version.value
    val customCoverMap = remember(coverVersion) { CustomCovers.loadAll(context) }
    var overflowMenu by remember { mutableStateOf(false) }
    var showExitConfirm by remember { mutableStateOf(false) }
    var menuGame by remember { mutableStateOf<GameInfo?>(null) }
    // Separate from menuGame: the category sheet REPLACES the game menu rather than nesting
    // inside it, so the menu closes as this opens and B backs out of one modal, not two.
    var categoryGame by remember { mutableStateOf<GameInfo?>(null) }
    // Category being renamed/deleted. Reachable by long-press from either presentation:
    // the section header (Grid/Shelf) or a row in the filter picker (List).
    var manageCategory by remember { mutableStateOf<String?>(null) }
    var showClearRecentsConfirm by remember { mutableStateOf(false) }
    // #9 custom library background — inert until the user picks an image.
    LaunchedEffect(Unit) { LibraryBackground.ensureLoaded(); CoverArtStyle.load() }
    // The animated background switched itself off because the last run died with it on screen
    // (LibraryBackground.armSaver). Say so -- silently reverting a setting the user chose reads
    // as the setting being broken, and the name tells them which one to avoid.
    LaunchedEffect(LibraryBackground.crashedSaver.value) {
        LibraryBackground.crashedSaver.value?.let { kind ->
            LibraryBackground.crashedSaver.value = null
            Toast.makeText(
                context,
                "Animated background turned off: ${LibraryBackground.saverName(kind)} crashed last time.",
                Toast.LENGTH_LONG,
            ).show()
        }
    }
    val backgroundPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { picked ->
        picked?.let { LibraryBackground.set(context, it) }
    }
    // The ELF a disc is being chosen for. Held across the picker round-trip because the result
    // callback has no idea which entry started it.
    var discForElf by remember { mutableStateOf<GameInfo?>(null) }
    // The ISO being set up for quick loading, held across its own picker round-trip.
    var quickLoadIso by remember { mutableStateOf<GameInfo?>(null) }
    var quickLoadBusy by remember { mutableStateOf(false) }
    var quickLoadResult by remember { mutableStateOf<String?>(null) }
    // Shown BEFORE the file picker: extraction writes gigabytes to internal storage, and a user
    // who finds that out afterwards has no way to undo it from here.
    var quickLoadConfirm by remember { mutableStateOf<GameInfo?>(null) }
    var quickLoadRemove by remember { mutableStateOf<GameInfo?>(null) }
    val scope = rememberCoroutineScope()
    val quickLoadElfPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { picked ->
        val iso = quickLoadIso
        quickLoadIso = null
        if (picked == null || iso == null) return@rememberLauncherForActivityResult
        quickLoadBusy = true
        scope.launch {
            val outcome = withContext(kotlinx.coroutines.Dispatchers.IO) {
                com.armsx2.QuickLoadSetup.run(context, iso, picked)
            }
            quickLoadBusy = false
            quickLoadResult = outcome
            // The extracted ELF is a NEW library entry; without this it stays invisible until
            // the next manual rescan, which reads as "nothing happened".
            viewModel.refresh()
        }
    }
    val discPickedMsg = str("games.elfDisc.set")
    val discFailedMsg = str("games.elfDisc.failed")
    val elfDiscPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { picked ->
        val elf = discForElf
        discForElf = null
        if (picked != null && elf != null) {
            // Persist the grant: this URI is read at BOOT, in a later process, long after the
            // picker is gone. Without takePersistableUriPermission the pairing survives in the
            // INI and then fails to open, which looks exactly like the bug being fixed.
            runCatching {
                context.contentResolver.takePersistableUriPermission(
                    picked, android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            val ok = runCatching {
                kr.co.iefriends.pcsx2.NativeApp.setElfDiscOverride(elf.uri.toString(), picked.toString())
            }.getOrDefault(false)
            Toast.makeText(context, if (ok) discPickedMsg else discFailedMsg, Toast.LENGTH_LONG).show()
        }
    }
    // Search: both the controller (A on the Search zone) AND a touch tap open the app's own D-pad +
    // touch keyboard (LibraryKeyboard). The search bar is no longer an editable TextField, so the
    // Android system IME never appears. (Registered once the library has loaded.)
    val showSearch = LibraryChromePreferences.showSearch.value
    val showRecents = LibraryChromePreferences.showRecents.value
    val searchPlaceholder = str("games.search.placeholder")
    LaunchedEffect(state.initialized, showSearch) {
        if (!showSearch && viewModel.state.value.query.isNotEmpty()) viewModel.setQuery("")
        HomeInputController.setSearchAction(state.initialized && showSearch) {
            LibraryKeyboard.open(viewModel.state.value.query, viewModel::setQuery, searchPlaceholder)
        }
    }
    LaunchedEffect(directories, nativeReady) { viewModel.load(directories, nativeReady) }
    // Another screen changed what is in the game folders (an arcade game imported): scan again.
    val refreshRequest = com.armsx2.data.library.LibraryRefresh.requests.intValue
    LaunchedEffect(refreshRequest, nativeReady, directories) {
        if (nativeReady) viewModel.onRefreshRequested(refreshRequest, directories)
    }
    // Memory Card Covers: look at the cards again when the library shows and when a game stops,
    // which is when a new save appears, then on the discs of games with no save. Nothing is drawn
    // again unless a save changed, and no disc is looked at twice.
    remember { com.armsx2.memcard.MemcardCovers.load() }
    remember { com.armsx2.memcard.OnlineIcons.init(context) }
    val memcardCoversOn = com.armsx2.memcard.MemcardCovers.enabled.value
    val emuState = MainActivityRuntime.eState.value
    // A set of online icons downloaded or deleted changes covers too.
    val onlineIcons = com.armsx2.memcard.OnlineIcons.generation.intValue
    LaunchedEffect(memcardCoversOn, emuState, state.allGames, onlineIcons) {
        if (memcardCoversOn) com.armsx2.memcard.MemcardCovers.refresh(
            context,
            state.allGames.filter { it.platform == GamePlatform.PS2 }.mapNotNull { g ->
                g.serial?.takeIf { it.isNotBlank() }?.let { com.armsx2.memcard.MemcardCovers.DiscGame(it, g.uri) }
            },
        )
    }
    val libraryTitles = {
        state.allGames.mapNotNull { g -> g.serial?.uppercase()?.let { it to g.displayTitle(EnglishTitles.enabled.value) } }.toMap()
    }
    if (MemcardIconViewerState.open.value) MemcardIconViewer(onClose = { MemcardIconViewerState.open.value = false }, titles = libraryTitles)
    if (MemcardIconViewerState.info.value) MemcardCoversInfo(onClose = { MemcardIconViewerState.info.value = false })
    if (MemcardIconViewerState.screensaver.value) ScreensaverSettings(onClose = { MemcardIconViewerState.screensaver.value = false })
    if (MemcardIconViewerState.online.value) {
        OnlineIconsBrowser(onClose = { MemcardIconViewerState.online.value = false }, librarySerials = { libraryTitles().keys })
    }
    // The screensaver, after the library has sat untouched for a while.
    LibraryScreensaverHost(titles = libraryTitles)
    DisposableEffect(viewModel, onOpenMenu) {
        HomeInputController.bind(viewModel, onOpenMenu, onOpenGameMenu = { menuGame = it })
        onDispose { HomeInputController.unbind(viewModel) }
    }

    CompositionLocalProvider(LocalCustomCoverMap provides customCoverMap) {
    ArmsBackdrop(
        // Full-bleed wallpaper: the library image + readability scrim, drawn edge-to-edge
        // (behind the gesture bar) so it never leaves an exposed strip at the bottom —
        // that strip was the "blue bar" in landscape.
        backgroundLayer = {
            // The screensaver's scrim is opaque from its first frame, so the backdrop stops while it
            // is up: the wave, Flurry or a GIF would otherwise redraw behind it every frame.
            if (!LibraryScreensaver.showing.value) {
                val libraryBg = LibraryBackground.uri.value
                if (libraryBg == null) {
                    // Default: the live PS3-XMB wave (XmbGlView, a GLES3 port of linkev's
                    // grid-displacement mesh, matching iOS). When GL can't init (older Mali without
                    // float-texture filtering, or any EGL failure), fall back to LibraryWaveBackground,
                    // a procedural PPSSPP-style animated background on the hardware 2D Canvas (no
                    // GLES3) that reads the same colour prefs as the GL wave. The bundled still is the
                    // placeholder shown during GL startup and sits hidden behind the wave once it is up.
                    // Custom backgrounds below override all of this.
                    if (LibraryBackground.solid.value) {
                        // One plain colour, nothing moving (issue #1094).
                        LibrarySolidBackground(Modifier.fillMaxSize())
                    } else if (LibraryBackground.flurry.value) {
                        // Flurry falls back to the 2D backdrop when GL cannot come up, as XmbGlView does.
                        var flurryGl by remember { mutableStateOf<Boolean?>(null) }
                        if (flurryGl == false) {
                            LibraryWaveBackground(Modifier.fillMaxSize())
                        } else {
                            AndroidView(
                                factory = {
                                    // currentSpec() resolves which saver, and a "random" preset to a
                                    // concrete one. Read once here at view creation, so random means
                                    // once per library open, not once per frame.
                                    SaverGlView(it, LibraryBackground.currentSpec()).apply {
                                        onGlStatus = { ok -> flurryGl = ok }
                                    }
                                },
                                modifier = Modifier.fillMaxSize(),
                                // Stops the render thread. Without it the EGL thread outlives the
                                // composition and keeps drawing to a dead surface.
                                onRelease = { it.stop() },
                            )
                        }
                    } else if (LibraryBackground.animated2D.value) {
                        // The user chose the lightweight 2D animated wave everywhere: the same
                        // backdrop GL-fail devices get, skipping the GLES3 XmbGlView.
                        LibraryWaveBackground(Modifier.fillMaxSize())
                    } else {
                        var xmbGlState by remember { mutableStateOf<Boolean?>(null) } // null=starting, true=up, false=failed
                        if (xmbGlState == false) {
                            LibraryWaveBackground(Modifier.fillMaxSize())
                        } else {
                            Image(
                                painter = painterResource(R.drawable.library_bg_xmb),
                                contentDescription = null,
                                modifier = Modifier.fillMaxSize(),
                                contentScale = ContentScale.Crop,
                            )
                        }
                        AndroidView(
                            factory = { XmbGlView(it).apply { onGlStatus = { ok -> xmbGlState = ok } } },
                            modifier = Modifier.fillMaxSize(),
                        )
                    }
                } else {
                    // User-picked still image / GIF (Coil handles both).
                    AsyncImage(
                        model = ImageRequest.Builder(context).data(libraryBg).crossfade(true).build(),
                        contentDescription = null,
                        modifier = Modifier.fillMaxSize(),
                        contentScale = ContentScale.Crop,
                    )
                }
                // Scrim so covers and text stay readable over the backdrop. A user-picked image can
                // be any brightness, so it gets the full dark scrim; the XMB is dark where the content
                // sits, so it gets only a light one.
                val scrimTop = if (libraryBg == null) 0.06f else 0.55f
                val scrimBottom = if (libraryBg == null) 0.20f else 0.80f
                Box(
                    Modifier.fillMaxSize().background(
                        Brush.verticalGradient(
                            listOf(
                                MaterialTheme.colorScheme.background.copy(alpha = scrimTop),
                                MaterialTheme.colorScheme.background.copy(alpha = scrimBottom),
                            ),
                        ),
                    ),
                )
            }
        },
    ) {
        BoxWithConstraints(modifier.fillMaxSize()) {
            val compact = maxWidth < 600.dp
            // Adaptive cells alone give a tablet MORE columns rather than BIGGER art, so scale the
            // cell width. Bigger cells mean bigger covers and fewer, better-spaced columns. Opt-in:
            // 1.0 everywhere until the user moves the Cover size slider.
            val coverScale = com.armsx2.ui.UiScale.coverScale.value
            val gridCellDp = (if (compact) 104f else 118f) * coverScale
            val columns = if (state.layout == LibraryLayout.Grid) {
                GridCells.Adaptive(gridCellDp.dp)
            } else {
                // List and Shelf are full-width rows.
                GridCells.Fixed(1)
            }
            // Column count feeds HomeInputController's Up/Down step. Shelf view lays
            // covers out in rows of `perShelf`, so it must report that count (not 1) —
            // otherwise Up/Down move one cover at a time (feeling like Left/Right) and
            // only the very first cover can step up into the Recents row.
            val estimatedColumns = when (state.layout) {
                // MUST track gridCellDp — this feeds HomeInputController's Up/Down step, so if the
                // estimate and the real column count diverge, controller navigation skips rows.
                LibraryLayout.Grid ->
                    (maxWidth.value / ((if (compact) 112f else 128f) * coverScale)).toInt().coerceAtLeast(1)
                LibraryLayout.Shelf ->
                    (maxWidth.value / (((if (compact) 84f else 100f) * coverScale) + 20f)).toInt().coerceIn(3, 8)
                LibraryLayout.List -> 1
            }
            LaunchedEffect(estimatedColumns) { HomeInputController.setColumnCount(estimatedColumns) }

            val gridState = rememberLazyGridState()
            val density = LocalDensity.current
            LaunchedEffect(gridState) {
                var lastFrame = withFrameNanos { it }
                while (true) {
                    val frame = withFrameNanos { it }
                    val dt = ((frame - lastFrame).coerceAtMost(50_000_000L)).toFloat() / 1_000_000_000f
                    lastFrame = frame
                    val velocity = HomeInputController.scrollVelocity.floatValue
                    if (abs(velocity) > 0.08f) {
                        val pxPerSecond = with(density) { 1500.dp.toPx() }
                        gridState.scrollBy(velocity * pxPerSecond * dt)
                    }
                }
            }
            // The Recently-Played games shown above the grid (empty while searching);
            // register them so the controller's Recents zone can launch them.
            val shownRecents = if (showRecents && state.recentGames.isNotEmpty() && state.query.isBlank()) {
                state.recentGames.take(10)
            } else {
                emptyList()
            }
            LaunchedEffect(shownRecents) {
                HomeInputController.setRecents(shownRecents.size) { i ->
                    shownRecents.getOrNull(i)?.let(viewModel::launch)
                }
            }
            // Camera-follow: while browsing with a controller (Grid zone), keep the
            // selected cover on screen. The grid has leading full-span items (toolbar,
            // search, recents section, All-Games header) before the game cells, so the
            // selected game's lazy-grid index = leading + its row (shelf) / flat index
            // (grid, list). Only scroll when it's actually off-screen so paging through a
            // visible screenful doesn't jitter. (Previously this only ran while searching,
            // so normal browsing never followed the selector.)
            val allGamesHeaderShown = shownRecents.isNotEmpty() &&
                state.initialized && state.visibleGames.isNotEmpty()
            // The cover the pad is on, or none under touch: the index is 0 from the start, so the
            // first cover wore the highlight whether or not a controller was ever used.
            // Only while the selector is in the grid: with it up in Recently Played (or the toolbar,
            // or search) the grid's remembered game drew a second outline, so two games looked
            // selected at once.
            val gridSelected = if (com.armsx2.ui.common.PadInput.active.value && HomeInputController.zone.value == HomeZone.Grid) {
                state.selectedIndex
            } else -1
            LaunchedEffect(state.selectedIndex, state.visibleGames.size, state.layout, HomeInputController.zone.value) {
                if (HomeInputController.zone.value != HomeZone.Grid) return@LaunchedEffect
                // Don't follow (and thus don't scroll away from the top) until the user
                // has actually navigated — otherwise a cold open snaps the grid to the
                // initially-selected cover and hides the toolbar/search/recents header.
                if (!HomeInputController.userNavigated) return@LaunchedEffect
                val sel = state.selectedIndex
                if (sel < 0 || state.visibleGames.isEmpty()) return@LaunchedEffect
                val leading = 1 + // toolbar
                    (if (state.initialized && showSearch) 1 else 0) + // search field
                    (if (shownRecents.isNotEmpty()) 1 else 0) + // recents section
                    (if (allGamesHeaderShown) 1 else 0) // All Games header
                val cols = estimatedColumns.coerceAtLeast(1)
                val target = leading + if (state.layout == LibraryLayout.Shelf) sel / cols else sel
                val vis = gridState.layoutInfo.visibleItemsInfo
                val first = vis.firstOrNull()?.index
                val last = vis.lastOrNull()?.index
                if (first == null || last == null || target < first || target > last) {
                    gridState.animateScrollToItem(target.coerceAtLeast(0))
                }
            }
            // Entering a chrome zone (Toolbar / Search / Recents) scrolls the grid to the
            // very top so those rows are on-screen when focused.
            LaunchedEffect(HomeInputController.zone.value) {
                if (HomeInputController.zone.value != HomeZone.Grid) gridState.animateScrollToItem(0)
            }

            // Keep covers/text out of the display's unsafe edge (cutout / rounded
            // corner) — add the cutout inset to the side padding. The full-bleed
            // shelf/recent rows only negate the base 8dp, so they stop at the safe
            // edge rather than bleeding under the cutout.
            val cutout = WindowInsets.displayCutout.asPaddingValues()
            val ld = LocalLayoutDirection.current

            // Toolbar position is an App setting. At the top it's the first grid item;
            // at the bottom it's a pinned bar (identical rounded-pill shape). The grid
            // reserves the matching inset so nothing hides behind whichever edge it's on.
            val toolbarBottom = ToolbarPositionPreferences.atBottom.value
            LaunchedEffect(toolbarBottom) { HomeInputController.setToolbarAtBottom(toolbarBottom) }
            val statusBarTop = WindowInsets.statusBars.asPaddingValues().calculateTopPadding()
            val navBarBottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
            val libraryToolbar: @Composable (Boolean) -> Unit = { bottomEdge ->
                // Register the toolbar button actions (left→right order) so the
                // controller's toolbar zone can fire them, and read the highlight
                // state so the focused button lights up.
                HomeInputController.setToolbarActions(
                    listOf(
                        onOpenMenu,
                        { viewModel.refresh() },
                        { viewModel.toggleLayout() },
                        { overflowMenu = true },
                    ),
                )
                // Highlights only while the pad drives the library: under touch the zones and the
                // grid's index still exist (0 from the start), but nobody chose them.
                val tb = HomeInputController.zone.value == HomeZone.Toolbar && com.armsx2.ui.common.PadInput.active.value
                val tbi = HomeInputController.toolbarIndex.intValue
                ArmsTopBar(
                    title = str("games.section.library"),
                    subtitle = if (state.scanning) {
                        str("games.scanningRoms")
                    } else if (com.armsx2.ArcadeOnly.enabled.value) {
                        // Arcade games only says so where the game count is, so the rest of the
                        // library is never just missing.
                        "${str("games.library.arcadeGames")}: ${state.allGames.count(com.armsx2.ArcadeOnly::isArcade)}"
                    } else {
                        "${str("games.library.totalGames")}: ${state.allGames.size}"
                    },
                    leading = {
                        RoundAction(
                            "☰",
                            str("games.overflow.openNavigation"),
                            onOpenMenu,
                            selected = tb && tbi == 0,
                            framed = true,
                            buttonSize = 44.dp,
                            buttonShape = RoundedCornerShape(14.dp),
                            subtleFrame = true,
                        )
                    },
                    actions = {
                        // Clock + battery, ahead of the buttons so it reads as status rather than
                        // as another control. Deliberately NOT controllerFocusable — it isn't
                        // interactive, and registering it would put a dead stop in the pad's path
                        // through the toolbar.
                        com.armsx2.ui.common.LibraryStatusCluster(
                            // align(): the title block makes the bar taller than this two-line
                            // cluster, so without it the pair sits high relative to the buttons.
                            Modifier.align(Alignment.CenterVertically).padding(end = 6.dp),
                            // Portrait: single compact row so the narrow bar doesn't cram it.
                            compact = LocalConfiguration.current.orientation ==
                                android.content.res.Configuration.ORIENTATION_PORTRAIT,
                        )
                        RoundAction(
                            "↻",
                            str("games.card.refresh"),
                            viewModel::refresh,
                            selected = tb && tbi == 1,
                            framed = false,
                        )
                        RoundAction(
                            when (state.layout) {
                                LibraryLayout.Grid -> "☷"
                                LibraryLayout.List -> "▦"
                                LibraryLayout.Shelf -> "▤"
                            },
                            str("games.toolbar.rows"),
                            viewModel::toggleLayout,
                            selected = tb && tbi == 2,
                            framed = false,
                        )
                        var overflowAnchor by remember {
                            mutableStateOf(androidx.compose.ui.geometry.Offset.Zero)
                        }
                        Box(
                            Modifier.onGloballyPositioned {
                                // Bottom-left of the button: the panel hangs below it, the way
                                // the dropdown it replaces did.
                                val p = it.positionInRoot()
                                overflowAnchor = androidx.compose.ui.geometry.Offset(
                                    p.x, p.y + it.size.height,
                                )
                            },
                        ) {
                            RoundAction(
                                "⋮",
                                str("games.toolbar.more"),
                                { overflowMenu = true },
                                selected = overflowMenu || tb && tbi == 3,
                                framed = false,
                            )
                            LibraryOverflowMenu(
                                expanded = overflowMenu,
                                selectedSort = state.sort,
                                use3dCovers = CoverArtStyle.use3d.value,
                                showGridNames = GridLabels.show.value,
                                customNames = com.armsx2.CustomNames.enabled.value,
                                englishTitles = EnglishTitles.enabled.value,
                                showHidden = com.armsx2.HiddenGames.showHidden.value,
                                arcadeOnly = com.armsx2.ArcadeOnly.enabled.value,
                                hasCustomBackground = LibraryBackground.uri.value != null,
                                onDismiss = { overflowMenu = false },
                                onOpenNavigation = onOpenMenu,
                                onSort = viewModel::setSort,
                                onToggleCoverStyle = { CoverArtStyle.set(!CoverArtStyle.use3d.value) },
                                onToggleGridNames = { GridLabels.set(!GridLabels.show.value) },
                                onToggleCustomNames = { com.armsx2.CustomNames.set(!com.armsx2.CustomNames.enabled.value) },
                                onToggleEnglishTitles = { EnglishTitles.set(!EnglishTitles.enabled.value) },
                                onToggleShowHidden = { viewModel.setShowHidden(!com.armsx2.HiddenGames.showHidden.value) },
                                onToggleArcadeOnly = { viewModel.setArcadeOnly(!com.armsx2.ArcadeOnly.enabled.value) },
                                onChooseBackground = { backgroundPicker.launch(arrayOf("image/*")) },
                                onClearBackground = LibraryBackground::clear,
                                onExitApp = { showExitConfirm = true },
                                anchor = overflowAnchor,
                            )
                            if (showExitConfirm) {
                                com.armsx2.ui.common.ConfirmOverlay(
                                    title = str("games.exit.title"),
                                    message = str("games.exit.message"),
                                    confirmLabel = str("games.toolbar.exit"),
                                    idPrefix = "library-exit",
                                    onConfirm = {
                                        showExitConfirm = false
                                        MainActivityRuntime.exitApp()
                                    },
                                    onDismiss = { showExitConfirm = false },
                                )
                            }
                        }
                    },
                    horizontalPadding = 0.dp,
                    bottomEdge = bottomEdge,
                )
            }
            val librarySearch: @Composable (Modifier) -> Unit = { modifier ->
                SearchField(
                    value = state.query,
                    onClick = { LibraryKeyboard.open(viewModel.state.value.query, viewModel::setQuery, searchPlaceholder) },
                    placeholder = searchPlaceholder,
                    modifier = modifier,
                    selected = HomeInputController.zone.value == HomeZone.Search && com.armsx2.ui.common.PadInput.active.value,
                    onClear = if (state.query.isNotEmpty()) { { viewModel.setQuery("") } } else null,
                )
            }
            // With the toolbar at the bottom, the search field sits just above it instead of
            // scrolling away with the top of the grid, and the pair stands a little off the
            // bottom edge, nearer the thumb.
            val searchPinned = toolbarBottom && state.initialized && showSearch
            LazyVerticalGrid(
                columns = columns,
                state = gridState,
                modifier = Modifier.fillMaxSize(),
                contentPadding = PaddingValues(
                    start = 8.dp + cutout.calculateStartPadding(ld),
                    end = 8.dp + cutout.calculateEndPadding(ld),
                    top = if (toolbarBottom) statusBarTop + 8.dp else 0.dp,
                    bottom = if (toolbarBottom) {
                        navBarBottom + 72.dp + BottomBarLift + if (searchPinned) 64.dp else 0.dp
                    } else 16.dp,
                ),
                horizontalArrangement = Arrangement.spacedBy(9.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                if (!toolbarBottom) {
                    item(span = { GridItemSpan(maxLineSpan) }) { libraryToolbar(false) }
                }
                if (state.initialized && showSearch && !toolbarBottom) {
                    item(span = { GridItemSpan(maxLineSpan) }) { librarySearch(Modifier.fillMaxWidth()) }
                }

                // List layout: one filter control instead of category sections. Stacking shelves
                // inside a single-column list just makes a longer list, so List narrows instead.
                //
                // A pill that opens a PadModal, NOT a DropdownMenu: a dropdown is its own focused
                // window and swallows pad keys, which is exactly why the overflow menu beside it
                // was already rebuilt the same way.
                if (state.layout == LibraryLayout.List && state.initialized &&
                    com.armsx2.GameCategories.names().isNotEmpty()
                ) {
                    item(span = { GridItemSpan(maxLineSpan) }) {
                        var picking by remember { mutableStateOf(false) }
                        val allLabel = str("library.category.all")
                        Row(
                            Modifier
                                .fillMaxWidth()
                                .padding(vertical = 4.dp)
                                .clip(RoundedCornerShape(12.dp))
                                .controllerFocusable("library-category-filter", RoundedCornerShape(12.dp),
                                    onConfirm = { picking = true })
                                .clickable { picking = true }
                                .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f))
                                .padding(horizontal = 14.dp, vertical = 10.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(
                                "\uD83C\uDFF7\uFE0F  " + (state.categoryFilter ?: allLabel),
                                Modifier.weight(1f),
                                color = MaterialTheme.colorScheme.onSurface,
                                style = MaterialTheme.typography.bodyMedium,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                            Text("\u25BE", color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        if (picking) {
                            com.armsx2.ui.common.PadModal(
                                key = "library-category-picker",
                                onDismiss = { picking = false },
                                alignment = Alignment.BottomCenter,
                            ) {
                                Surface(
                                    modifier = Modifier.fillMaxWidth(),
                                    shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp),
                                    color = MaterialTheme.colorScheme.surface,
                                    tonalElevation = 2.dp,
                                ) {
                                    Column(
                                        Modifier.fillMaxWidth().heightIn(max = 480.dp)
                                            .verticalScroll(rememberScrollState())
                                            .padding(horizontal = 20.dp, vertical = 20.dp),
                                        verticalArrangement = Arrangement.spacedBy(4.dp),
                                    ) {
                                        SectionTitle(str("library.category.filter"))
                                        Spacer(Modifier.height(6.dp))
                                        (listOf<String?>(null) + com.armsx2.GameCategories.names()).forEach { name ->
                                            val label = name ?: allLabel
                                            val focusId = name?.let { "category-pick-$it" } ?: "category-pick"
                                            Row(
                                                Modifier
                                                    .fillMaxWidth()
                                                    .clip(RoundedCornerShape(10.dp))
                                                    .controllerFocusable(focusId, RoundedCornerShape(10.dp),
                                                        onConfirm = { viewModel.setCategoryFilter(name); picking = false })
                                                    .combinedClickable(
                                                        onClick = { viewModel.setCategoryFilter(name); picking = false },
                                                        // "All games" is not a category and has nothing to manage.
                                                        onLongClick = name?.let { { picking = false; manageCategory = it } },
                                                    )
                                                    .padding(vertical = 12.dp, horizontal = 8.dp),
                                                verticalAlignment = Alignment.CenterVertically,
                                            ) {
                                                Text(
                                                    label,
                                                    Modifier.weight(1f),
                                                    color = MaterialTheme.colorScheme.onSurface,
                                                    maxLines = 1,
                                                    overflow = TextOverflow.Ellipsis,
                                                )
                                                if (state.categoryFilter == name) {
                                                    Text("\u2713", color = MaterialTheme.colorScheme.primary)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                if (shownRecents.isNotEmpty()) {
                    val recentsSelected = HomeInputController.zone.value == HomeZone.Recents && com.armsx2.ui.common.PadInput.active.value
                    val recentSel = if (recentsSelected) HomeInputController.recentIndex.intValue else -1
                    item(span = { GridItemSpan(maxLineSpan) }) {
                        Column {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                // In shelf view nudge the header right so it lines up with
                                // the first cover's left edge (the shelf's 12dp inset).
                                SectionTitle(
                                    str("games.section.recentlyPlayed"),
                                    modifier = Modifier.padding(
                                        start = if (state.layout == LibraryLayout.Shelf) 4.dp else 0.dp,
                                    ),
                                )
                                Spacer(Modifier.width(10.dp))
                                val clearAll = { showClearRecentsConfirm = true }
                                LaunchedEffect(Unit) { HomeInputController.setClearAll(clearAll) }
                                // Its outline is the library selector's (Up from the Recently
                                // Played row), not Compose focus's: Compose put focus on this, the
                                // library's first focusable control, by itself, and its ring then
                                // stayed on while the selector was somewhere else.
                                val clearAllSelected = recentsSelected && HomeInputController.clearAllSelected.value
                                Surface(
                                    onClick = clearAll,
                                    modifier = Modifier
                                        .controllerFocusable(
                                            controllerId = "home.recents.clearAll",
                                            shape = RoundedCornerShape(12.dp),
                                            onConfirm = clearAll,
                                            ring = false,
                                        )
                                        .then(
                                            if (clearAllSelected) Modifier
                                                .border(3.dp, Color(0xFF3DA5FF).copy(alpha = 0.30f), RoundedCornerShape(12.dp))
                                                .border(1.5.dp, Color(0xFF3DA5FF), RoundedCornerShape(12.dp))
                                            else Modifier,
                                        ),
                                    shape = RoundedCornerShape(12.dp),
                                    color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f),
                                ) {
                                    Text(
                                        str("games.recent.clearAll"),
                                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 5.dp),
                                        style = MaterialTheme.typography.labelMedium,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            }
                            Spacer(Modifier.height(9.dp))
                            if (state.layout == LibraryLayout.Shelf) {
                                // Same frosted-glass plank as All Games (bagas: one
                                // shelf design everywhere).
                                GameShelf(
                                    games = shownRecents,
                                    shelfRes = R.drawable.shelf_frosted,
                                    coverWidth = ((if (compact) 84f else 100f) * coverScale).dp,
                                    scroll = true,
                                    selectedIndex = recentSel,
                                    onLaunch = { viewModel.launch(it) },
                                    onDetails = { menuGame = it },
                                    modifier = Modifier.layout { measurable, constraints ->
                                        val edge = 8.dp.roundToPx()
                                        val placeable = measurable.measure(
                                            constraints.copy(
                                                minWidth = constraints.maxWidth + edge * 2,
                                                maxWidth = constraints.maxWidth + edge * 2,
                                            ),
                                        )
                                        layout(constraints.maxWidth, placeable.height) { placeable.placeRelative(-edge, 0) }
                                    },
                                )
                            } else {
                                val recentsRowState = rememberLazyListState()
                                LaunchedEffect(recentSel) {
                                    if (recentSel >= 0) recentsRowState.animateScrollToItem(recentSel)
                                }
                                LazyRow(
                                    state = recentsRowState,
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .layout { measurable, constraints ->
                                            val edge = 8.dp.roundToPx()
                                            val placeable = measurable.measure(
                                                constraints.copy(
                                                    minWidth = constraints.minWidth + edge * 2,
                                                    maxWidth = constraints.maxWidth + edge * 2,
                                                ),
                                            )
                                            layout(constraints.maxWidth, placeable.height) {
                                                placeable.placeRelative(-edge, 0)
                                            }
                                        },
                                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                                    contentPadding = PaddingValues(horizontal = 8.dp),
                                ) {
                                    itemsIndexed(shownRecents, key = { _, g -> g.uri.toString() }) { index, game ->
                                        RecentGameCard(
                                            game = game,
                                            selected = index == recentSel,
                                            onClick = { viewModel.launch(game) },
                                            onDetails = { menuGame = game },
                                        )
                                    }
                                }
                            }
                        }
                    }
                }

                // Category sections, one row each, sitting between Recently Played and the
                // full library. Grid and Shelf only: List gets a dropdown filter in the toolbar
                // instead, because stacking rows in a one-column list just makes a longer list.
                //
                // Hidden while SEARCHING, exactly like Recently Played above — a search should
                // show matches, not matches re-sorted into shelves.
                if (state.layout != LibraryLayout.List && state.query.isBlank() && state.initialized) {
                    val categoryNames = com.armsx2.GameCategories.names()
                    categoryNames.forEach { categoryName ->
                        val members = com.armsx2.GameCategories.members(categoryName)
                        // Resolve against the games actually in the library, so a category
                        // holding a game the user has since deleted simply shows fewer, rather
                        // than an empty shelf with a title over it.
                        val categoryGames = state.visibleGames.filter { g ->
                            g.settingsKey?.let { it in members } == true
                        }
                        if (categoryGames.isEmpty()) return@forEach
                        item(span = { GridItemSpan(maxLineSpan) }, key = "category-$categoryName") {
                            Column {
                                SectionTitle(
                                    categoryName,
                                    detail = categoryGames.size.toString(),
                                    modifier = Modifier
                                        .padding(start = if (state.layout == LibraryLayout.Shelf) 4.dp else 0.dp)
                                        .combinedClickable(
                                            onClick = {},
                                            onLongClick = { manageCategory = categoryName },
                                        ),
                                )
                                Spacer(Modifier.height(9.dp))
                                if (state.layout == LibraryLayout.Shelf) {
                                    GameShelf(
                                        games = categoryGames,
                                        shelfRes = R.drawable.shelf_frosted,
                                        coverWidth = ((if (compact) 84f else 100f) * coverScale).dp,
                                        scroll = true,
                                        selectedIndex = -1,
                                        onLaunch = { viewModel.launch(it) },
                                        onDetails = { menuGame = it },
                                        modifier = Modifier.layout { measurable, constraints ->
                                            val edge = 8.dp.roundToPx()
                                            val placeable = measurable.measure(
                                                constraints.copy(
                                                    minWidth = constraints.maxWidth + edge * 2,
                                                    maxWidth = constraints.maxWidth + edge * 2,
                                                ),
                                            )
                                            layout(constraints.maxWidth, placeable.height) {
                                                placeable.placeRelative(-edge, 0)
                                            }
                                        },
                                    )
                                } else {
                                    LazyRow(
                                        modifier = Modifier.fillMaxWidth(),
                                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                                        contentPadding = PaddingValues(horizontal = 8.dp),
                                    ) {
                                        itemsIndexed(categoryGames, key = { _, g -> g.uri.toString() }) { _, game ->
                                            RecentGameCard(
                                                game = game,
                                                selected = false,
                                                onClick = { viewModel.launch(game) },
                                                onDetails = { menuGame = game },
                                            )
                                        }
                                    }
                                }
                                Spacer(Modifier.height(4.dp))
                            }
                        }
                    }
                }

                // Separate the Recently Played shelf from the full library with an
                // "All Games" header so the two rows don't run together.
                if (shownRecents.isNotEmpty() && state.initialized && state.visibleGames.isNotEmpty()) {
                    item(span = { GridItemSpan(maxLineSpan) }) {
                        HorizontalDivider(
                            modifier = Modifier.padding(vertical = 8.dp),
                            color = MaterialTheme.colorScheme.outline.copy(alpha = 0.34f),
                        )
                    }
                }

                if (!state.initialized) {
                    item(span = { GridItemSpan(maxLineSpan) }) {
                        Box(Modifier.fillMaxWidth().height(240.dp), contentAlignment = Alignment.Center) {
                            CircularProgressIndicator()
                        }
                    }
                } else if (state.visibleGames.isEmpty()) {
                    // Arcade games only with none to show: not the no-folders screen, which a blank
                    // search otherwise means.
                    if (com.armsx2.ArcadeOnly.enabled.value && state.query.isBlank()) {
                        arcadeOnlyEmpty { viewModel.setArcadeOnly(false) }
                    } else {
                        val reason = when {
                            state.query.isNotBlank() -> EmptyLibraryReason.Searching
                            directories.isEmpty() -> EmptyLibraryReason.NoFolders
                            state.allGames.isNotEmpty() -> EmptyLibraryReason.Filtered
                            state.error != null -> EmptyLibraryReason.ScanFailed
                            else -> EmptyLibraryReason.NoGames
                        }
                        emptyLibrary(reason)
                    }
                } else if (state.layout == LibraryLayout.Shelf) {
                    // Fill each plank: chunk by how many covers fit the shelf width.
                    val shelfCoverW = ((if (compact) 84f else 100f) * coverScale).dp
                    val perShelf = (maxWidth.value / (shelfCoverW.value + 20f)).toInt().coerceIn(3, 8)
                    val shelfRows = state.visibleGames.chunked(perShelf)
                    items(
                        shelfRows.size,
                        span = { GridItemSpan(maxLineSpan) },
                        key = { "shelf_$it" },
                    ) { rowIndex ->
                        GameShelf(
                            games = shelfRows[rowIndex],
                            shelfRes = R.drawable.shelf_frosted,
                            coverWidth = shelfCoverW,
                            scroll = false,
                            // Every row lays out on the same perShelf-slot grid, so a
                            // short last row keeps its covers packed left in sequence.
                            slotsPerRow = perShelf,
                            selectedIndex = gridSelected,
                            startIndex = rowIndex * perShelf,
                            onLaunch = { viewModel.launch(it) },
                            onDetails = { menuGame = it },
                            // Bleed past the grid's 8dp side padding so the glass shelf
                            // reaches both screen edges instead of floating inset.
                            modifier = Modifier.layout { measurable, constraints ->
                                val edge = 8.dp.roundToPx()
                                val placeable = measurable.measure(
                                    constraints.copy(
                                        minWidth = constraints.maxWidth + edge * 2,
                                        maxWidth = constraints.maxWidth + edge * 2,
                                    ),
                                )
                                layout(constraints.maxWidth, placeable.height) { placeable.placeRelative(-edge, 0) }
                            },
                        )
                    }
                } else {
                    itemsIndexed(
                        state.visibleGames,
                        key = { _, game -> game.uri.toString() },
                        contentType = { _, _ -> state.layout.name },
                    ) { index, game ->
                        if (state.layout == LibraryLayout.Grid) {
                            GameGridCard(
                                game = game,
                                selected = index == gridSelected,
                                onSelect = { viewModel.setSelection(index) },
                                onLaunch = { viewModel.launch(game) },
                                onDetails = { menuGame = game },
                            )
                        } else {
                            GameListCard(
                                game = game,
                                selected = index == gridSelected,
                                onClick = { viewModel.setSelection(index); viewModel.launch(game) },
                                onDetails = { menuGame = game },
                            )
                        }
                    }
                }
            }

            // Pinned bottom toolbar (App setting) — same rounded-pill component as the
            // top placement. Match the top's width by applying the SAME side inset the
            // grid's contentPadding gives the top bar (8dp + display cutout); otherwise
            // the bottom bar spans edge-to-edge and reads wider than the top.
            if (toolbarBottom) {
                Column(
                    Modifier
                        .align(Alignment.BottomCenter)
                        .fillMaxWidth()
                        .padding(
                            start = 8.dp + cutout.calculateStartPadding(ld),
                            end = 8.dp + cutout.calculateEndPadding(ld),
                            bottom = BottomBarLift,
                        ),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    if (searchPinned) librarySearch(Modifier.fillMaxWidth())
                    libraryToolbar(true)
                }
            }
        }
        // The keyboard is hosted once in WindowImpl, above every surface — hosting it here as
        // well would draw it twice, and a per-screen host is what made it invisible from
        // Settings (a nav destination that unmounts this screen).
    }
    }

    // Sits outside the grid so it draws over the whole library. Not an AlertDialog — a Compose
    // dialog is its own window and would swallow the D-pad, and this has to be pad-navigable.
    if (showClearRecentsConfirm) {
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("games.recent.clearAll.title"),
            message = str("games.recent.clearAll.message"),
            confirmLabel = str("games.recent.clearAll"),
            destructive = true,
            idPrefix = "clear-recents",
            onConfirm = {
                viewModel.clearRecent()
                showClearRecentsConfirm = false
            },
            onDismiss = { showClearRecentsConfirm = false },
        )
    }

    menuGame?.let { game ->
        // Tri-state on purpose: null while identifying, blank when the image cannot be identified.
        // produceState alone cannot tell those apart — both are null — so an unidentifiable game
        // would sit on "…" forever, reading as still-loading when it is actually unknown.
        val menuCRC by androidx.compose.runtime.produceState<String?>(initialValue = null, game.uri) {
            value = com.armsx2.DiscIdentity.resolve(game.uri, game.serial) ?: ""
        }
        // A bottom-aligned panel rather than a ModalBottomSheet: that is its own focused
        // Android window, so every row in here was unreachable by pad. Same look — it still
        // rises from the bottom edge, full width, rounded at the top. Swipe-to-dismiss is the
        // one thing lost; B and a tap on the scrim both close it.
        com.armsx2.ui.common.PadModal(
            key = "game-menu",
            onDismiss = { menuGame = null },
            alignment = Alignment.BottomCenter,
        ) {
          Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 2.dp,
          ) {
            Column(
                Modifier.fillMaxWidth().heightIn(max = 520.dp).verticalScroll(rememberScrollState()).padding(start = 8.dp, end = 8.dp, bottom = 20.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                // Keeps the sheet's grab-handle silhouette now that the real one is gone.
                Box(Modifier.fillMaxWidth().padding(top = 10.dp, bottom = 2.dp), contentAlignment = Alignment.Center) {
                    Box(
                        Modifier
                            .size(width = 32.dp, height = 4.dp)
                            .clip(RoundedCornerShape(2.dp))
                            .background(MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f)),
                    )
                }
                Text(
                    game.displayTitle(EnglishTitles.enabled.value),
                    style = MaterialTheme.typography.titleLarge,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp),
                )
                // Serial and CRC — the two halves of a <SERIAL>_<CRC>.pnach filename.
                val identity = buildList {
                    game.serial?.takeIf { it.isNotBlank() }?.let(::add)
                    add("CRC " + when (menuCRC) {
                        null -> "…"   // still identifying
                        "" -> "—"     // identified as unknown
                        else -> menuCRC
                    })
                }.joinToString("  ·  ")
                Text(
                    identity,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 8.dp),
                )
                GameMenuAction("▶", str("action.play"), "game-menu.play") {
                    menuGame = null
                    viewModel.launch(game)
                }
                // Save states for this game, straight from the library. Only offered when some
                // exist — a "Load state" row that opens onto nothing is worse than no row.
                val hasSaves by androidx.compose.runtime.produceState(initialValue = false, game.serial) {
                    value = withContext(Dispatchers.IO) {
                        com.armsx2.ui.saves.SaveCatalog.hasSaves(context, game.serial)
                    }
                }
                if (hasSaves)
                {
                    GameMenuAction("💾", str("games.loadState"), "game-menu.loadstate") {
                        menuGame = null
                        // The same Save Manager the drawer opens, listing every game's saves,
                        // scrolled to this one. It reads the save folders and the library, so it
                        // needs no game in context.
                        com.armsx2.navigation.UiNavigator.navigate(
                            com.armsx2.navigation.AppRoute.SaveManager(focusSerial = game.serial),
                        )
                    }
                }
                GameMenuAction("⚙", str("action.settings"), "game-menu.settings") {
                    menuGame = null
                    onOpenGameSettings(game)
                }
                // Per-game BIOS: open the BIOS manager scoped to THIS game (no need to load it),
                // since the BIOS manager isn't reachable from the in-game menu.
                GameMenuAction("📀", str("bios.perGame.menu"), "game-menu.bios") {
                    menuGame = null
                    com.armsx2.navigation.UiNavigator.navigate(com.armsx2.navigation.AppRoute.BiosManager(game))
                }
                // Cover art from another region, for THIS game only. The library-wide switch
                // in the overflow menu is the wrong grain by itself: wanting the Japanese cover
                // for a couple of games does not mean wanting every Western cover swapped. Only
                // offered for a game we can actually look up — the index is keyed by serial.
                game.serial?.takeIf { it.isNotBlank() }?.let { gameSerial ->
                    val coverCtx = context
                    // Read the generation so this row (and the grid behind it) recomposes on a pin.
                    com.armsx2.CoverRegionIndex.perGameGeneration.intValue
                    val pinned = com.armsx2.CoverRegionIndex.regionFor(gameSerial)
                    GameMenuAction(
                        "A/あ",
                        str("games.overflow.coverRegion"),
                        "game-menu.coverregion",
                        trailing = str(
                            when (pinned) {
                                1 -> "games.overflow.coverRegion.usa"
                                2 -> "games.overflow.coverRegion.eur"
                                3 -> "games.overflow.coverRegion.jpn"
                                0 -> "games.overflow.coverRegion.disc"
                                else -> "games.coverRegion.library"
                            },
                        ),
                    ) {
                        // Cycles Library -> Disc -> USA -> EUR -> Jpn -> Library. "Library" is the
                        // absence of a pin, which is why it is null and not a fifth region.
                        val next = when (pinned) {
                            null -> 0
                            3 -> null
                            else -> pinned + 1
                        }
                        com.armsx2.CoverRegionIndex.setFor(gameSerial, next)
                        if (next != null && next != 0)
                            com.armsx2.CoverRegionIndex.ensureBuilt(coverCtx)
                        // Menu stays open: picking a region is a cycle, and closing after every
                        // press would mean re-opening the menu three times to reach Japan.
                    }
                }
                // Per-game memory cards without booting the game. The card picker already
                // does per-game assignment whenever it is handed a game — until now the only
                // caller that handed it one was the in-game menu, so from the library you got
                // the global slots and no way to reach the per-game ones.
                GameMenuAction("🗃️", str("memcard.perGame.menu"), "game-menu.memcard") {
                    menuGame = null
                    com.armsx2.navigation.UiNavigator.navigate(
                        com.armsx2.navigation.AppRoute.MemoryCardManager(game))
                }
                // Pin to the launcher (issue #242). The action was lost when this menu was
                // rebuilt, leaving HomeShortcuts with no call site at all (issue #335).
                // pin() returns false only when the launcher can't pin — surface that.
                val addToHomeFailed = str("games.addToHome.unsupported")
                GameMenuAction("📌", str("games.addToHome"), "game-menu.pin") {
                    menuGame = null
                    // pin() fetches the cover first, normally from the library's image cache.
                    scope.launch {
                        if (!com.armsx2.HomeShortcuts.pin(context, game))
                            Toast.makeText(context, addToHomeFailed, Toast.LENGTH_LONG).show()
                    }
                }
                // Only offered when the game is actually in Recently Played — this drops
                // just this one entry, unlike the library-wide "Show Recently Played" toggle.
                if (state.recentGames.any { it.uri == game.uri }) {
                    GameMenuAction("🕐", str("games.removeRecent"), "game-menu.recent") {
                        viewModel.removeFromRecent(game)
                        menuGame = null
                    }
                }
                // Discs only: sets up the host:-loading ("quick load") layout for a game that
                // wants one, by extracting this disc's files and pairing a modified ELF with it.
                // Android cannot mount an ISO, so this is the only way the method is reachable
                // here at all. An arcade game is not a disc either, nor is a playlist of discs.
                if (!game.uri.toString().endsWith(".elf", ignoreCase = true) &&
                    !game.extension.equals("ELF", ignoreCase = true) &&
                    game.extension != com.armsx2.arcade.Arcade.BADGE &&
                    game.discs.isEmpty()
                ) {
                    GameMenuAction("⚡", str("games.quickLoad"), "game-menu.quickload") {
                        menuGame = null
                        quickLoadConfirm = game
                    }
                }
                // Only for ELFs: this pairs a boot ELF with the disc it needs, which is
                // meaningless for a disc entry (it IS the disc). Desktop exposes the same thing
                // as Properties -> Disc Path.
                if (game.uri.toString().endsWith(".elf", ignoreCase = true) ||
                    game.extension.equals("ELF", ignoreCase = true)
                ) {
                    GameMenuAction("💿", str("games.elfDisc"), "game-menu.elfdisc") {
                        menuGame = null
                        discForElf = game
                        elfDiscPicker.launch(arrayOf("*/*"))
                    }
                }
                if (com.armsx2.QuickLoadSetup.isInstalledElf(game)) {
                    GameMenuAction("🧹", str("games.quickLoad.remove"), "game-menu.quickload.remove") {
                        menuGame = null
                        quickLoadRemove = game
                    }
                }
                GameMenuAction("🏷️", str("games.categories"), "game-menu.categories") {
                    menuGame = null
                    categoryGame = game
                }
                val hidden = com.armsx2.HiddenGames.isHidden(game)
                GameMenuAction(if (hidden) "◍" else "🚫", str(if (hidden) "games.unhide" else "games.hide"), "game-menu.hide") {
                    viewModel.setHidden(game, !hidden)
                    menuGame = null
                }
                GameMenuAction("⚑", str("bugreport.menu.game"), "game-menu.report") {
                    menuGame = null
                    scope.launch { com.armsx2.ui.bugreport.BugReportFlow.openForGame(context, game) }
                }
            }
          }
        }
    }

    categoryGame?.let { game ->
        CategorySheet(game = game, onDismiss = { categoryGame = null })
    }

    // After a crash: the evidence was set aside at startup, and the library is where the user is.
    com.armsx2.ui.bugreport.CrashReportPrompt()

    quickLoadConfirm?.let { game ->
        val needBytes = remember(game.uri) { com.armsx2.QuickLoadSetup.estimatedBytes(context, game) }
        val freeBytes = remember(game.uri) { com.armsx2.QuickLoadSetup.freeBytes() }
        val need = android.text.format.Formatter.formatShortFileSize(context, needBytes)
        val free = android.text.format.Formatter.formatShortFileSize(context, freeBytes)
        // 1.15x: extraction needs headroom over the ISO's own size, and running the storage to
        // zero mid-copy is a worse outcome than declining to start.
        val tight = needBytes > 0 && freeBytes < (needBytes * 115 / 100)
        com.armsx2.ui.common.PadModal(
            key = "quickload-confirm",
            onDismiss = { quickLoadConfirm = null },
            alignment = Alignment.Center,
        ) {
            Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surface, tonalElevation = 3.dp) {
                Column(
                    Modifier.padding(24.dp).widthIn(max = 460.dp).verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    Text(str("games.quickLoad.confirmTitle"), style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurface)
                    Text(
                        String.format(str("games.quickLoad.confirmBody"), need, free),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    if (tight) {
                        Text(
                            String.format(str("games.quickLoad.confirmLowSpace"), need, free),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.error,
                        )
                    }
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                        androidx.compose.material3.TextButton(onClick = { quickLoadConfirm = null }) {
                            Text(str("action.cancel"))
                        }
                        Spacer(Modifier.width(8.dp))
                        androidx.compose.material3.TextButton(onClick = {
                            quickLoadIso = game
                            quickLoadConfirm = null
                            quickLoadElfPicker.launch(arrayOf("*/*"))
                        }) { Text(str("games.quickLoad.continue")) }
                    }
                }
            }
        }
    }

    quickLoadRemove?.let { elf ->
        val okMsg = str("games.quickLoad.removed")
        val failMsg = str("games.quickLoad.removeFailed")
        com.armsx2.ui.common.PadModal(
            key = "quickload-remove",
            onDismiss = { quickLoadRemove = null },
            alignment = Alignment.Center,
        ) {
            Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surface, tonalElevation = 3.dp) {
                Column(
                    Modifier.padding(24.dp).widthIn(max = 440.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    Text(str("games.quickLoad.removeConfirm"),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurface)
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                        androidx.compose.material3.TextButton(onClick = { quickLoadRemove = null }) {
                            Text(str("action.cancel"))
                        }
                        Spacer(Modifier.width(8.dp))
                        androidx.compose.material3.TextButton(onClick = {
                            quickLoadRemove = null
                            scope.launch {
                                val ok = withContext(kotlinx.coroutines.Dispatchers.IO) {
                                    com.armsx2.QuickLoadSetup.remove(elf)
                                }
                                Toast.makeText(context, if (ok) okMsg else failMsg, Toast.LENGTH_LONG).show()
                                viewModel.refresh()
                            }
                        }) {
                            Text(str("games.quickLoad.remove"), color = MaterialTheme.colorScheme.error)
                        }
                    }
                }
            }
        }
    }

    if (quickLoadBusy) {
        com.armsx2.ui.common.PadModal(key = "quickload-busy", onDismiss = {}, alignment = Alignment.Center) {
            Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surface, tonalElevation = 3.dp) {
                Row(Modifier.padding(24.dp), verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator()
                    Spacer(Modifier.width(16.dp))
                    Text(str("games.quickLoad.working"), color = MaterialTheme.colorScheme.onSurface)
                }
            }
        }
    }
    quickLoadResult?.let { message ->
        com.armsx2.ui.common.PadModal(
            key = "quickload-result",
            onDismiss = { quickLoadResult = null },
            alignment = Alignment.Center,
        ) {
            Surface(shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surface, tonalElevation = 3.dp) {
                Column(Modifier.padding(24.dp).widthIn(max = 420.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                    Text(message, color = MaterialTheme.colorScheme.onSurface)
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                        androidx.compose.material3.TextButton(onClick = { quickLoadResult = null }) {
                            Text(str("action.ok"))
                        }
                    }
                }
            }
        }
    }

    if (com.armsx2.CoverSource.editing.value) {
        CoverSourceSheet(onDismiss = { com.armsx2.CoverSource.editing.value = false })
    }

    manageCategory?.let { category ->
        CategoryManageSheet(
            category = category,
            onDismiss = { manageCategory = null },
            onRenamed = { from, to ->
                com.armsx2.GameCategories.rename(from, to)
                // Follow the rename if this was the active filter, rather than dropping the
                // user back to All Games because the name they were looking at stopped existing.
                if (state.categoryFilter == from) viewModel.setCategoryFilter(to)
                manageCategory = null
            },
            onDeleted = {
                com.armsx2.GameCategories.delete(category)
                if (state.categoryFilter == category) viewModel.setCategoryFilter(null)
                manageCategory = null
            },
        )
    }
}

/**
 * Where covers are downloaded from (#1086): a GitHub repository laid out like xlenore's ps2-covers
 * (owner/repo), or an address with {serial} in it; Default goes back to xlenore's.
 */
@Composable
private fun CoverSourceSheet(onDismiss: () -> Unit) {
    var text by remember { mutableStateOf(com.armsx2.CoverSource.custom.value) }
    val ok = com.armsx2.CoverSource.valid(text)
    com.armsx2.ui.common.PadModal(
        key = "cover-source",
        onDismiss = onDismiss,
        alignment = Alignment.BottomCenter,
    ) {
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 2.dp,
        ) {
            Column(
                Modifier.fillMaxWidth().heightIn(max = 480.dp).verticalScroll(rememberScrollState())
                    .padding(horizontal = 20.dp, vertical = 20.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionTitle(str("covers.source"))
                Text(
                    str("covers.source.desc"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                androidx.compose.material3.OutlinedTextField(
                    value = text,
                    onValueChange = { text = it },
                    singleLine = true,
                    isError = !ok,
                    placeholder = { Text("xlenore/ps2-covers") },
                    supportingText = if (ok) null else ({ Text(str("covers.source.invalid")) }),
                    modifier = Modifier.fillMaxWidth(),
                )
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.End,
                ) {
                    androidx.compose.material3.TextButton(onClick = {
                        com.armsx2.CoverSource.set("")
                        onDismiss()
                    }) { Text(str("covers.source.default")) }
                    androidx.compose.material3.TextButton(
                        enabled = ok,
                        onClick = {
                            com.armsx2.CoverSource.set(text)
                            onDismiss()
                        },
                    ) { Text(str("action.save")) }
                }
            }
        }
    }
}

/**
 * Rename or delete one category. Reached by long-pressing its section header (Grid/Shelf) or its
 * row in the filter picker (List) -- the two places the name is already on screen, so there is no
 * separate management screen to find.
 *
 * Delete asks first and says what it does NOT do: the games stay in the library. Without that line
 * "Delete category" reads like it might remove the games in it, which is the one thing a user
 * cannot undo from here.
 */
@Composable
private fun CategoryManageSheet(
    category: String,
    onDismiss: () -> Unit,
    onRenamed: (String, String) -> Unit,
    onDeleted: () -> Unit,
) {
    var name by remember(category) { mutableStateOf(category) }
    var confirmingDelete by remember(category) { mutableStateOf(false) }
    val count = com.armsx2.GameCategories.members(category).size

    com.armsx2.ui.common.PadModal(
        key = "category-manage",
        onDismiss = onDismiss,
        alignment = Alignment.BottomCenter,
    ) {
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 2.dp,
        ) {
            Column(
                Modifier.fillMaxWidth().heightIn(max = 480.dp).verticalScroll(rememberScrollState())
                    .padding(horizontal = 20.dp, vertical = 20.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionTitle(category, detail = count.toString())

                androidx.compose.material3.OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    singleLine = true,
                    label = { Text(str("games.categories.rename")) },
                    modifier = Modifier.fillMaxWidth(),
                )
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.End,
                ) {
                    androidx.compose.material3.TextButton(
                        enabled = name.isNotBlank() && name.trim() != category,
                        onClick = { onRenamed(category, name.trim()) },
                    ) { Text(str("games.categories.rename")) }
                }

                HorizontalDivider(color = MaterialTheme.colorScheme.outline.copy(alpha = 0.3f))

                if (!confirmingDelete) {
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(12.dp))
                            .controllerFocusable("category-delete", RoundedCornerShape(12.dp),
                                onConfirm = { confirmingDelete = true })
                            .clickable { confirmingDelete = true }
                            .padding(vertical = 12.dp, horizontal = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text("\uD83D\uDDD1\uFE0F", Modifier.padding(end = 10.dp))
                        Text(
                            str("games.categories.delete"),
                            color = MaterialTheme.colorScheme.error,
                            style = MaterialTheme.typography.bodyMedium,
                        )
                    }
                } else {
                    Text(
                        String.format(str("games.categories.deleteConfirm"), category),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurface,
                    )
                    Row(
                        Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.End,
                    ) {
                        androidx.compose.material3.TextButton(onClick = { confirmingDelete = false }) {
                            Text(str("action.cancel"))
                        }
                        Spacer(Modifier.width(8.dp))
                        androidx.compose.material3.TextButton(onClick = onDeleted) {
                            Text(
                                str("games.categories.delete"),
                                color = MaterialTheme.colorScheme.error,
                            )
                        }
                    }
                }
            }
        }
    }
}

/**
 * Assigns one game to categories. Checkboxes rather than a single choice because a category is a
 * TAG — see [com.armsx2.GameCategories] — so "Onimusha" and "Favorites" are both allowed at once.
 *
 * Stays open on every toggle: filing a game usually means ticking more than one box, and closing
 * after each would mean re-opening the menu for the second.
 */
@Composable
private fun CategorySheet(game: GameInfo, onDismiss: () -> Unit) {
    val key = game.settingsKey
    var newName by remember { mutableStateOf("") }
    // Subscribe to edits: names() reads GameCategories.version internally.
    val names = com.armsx2.GameCategories.names()

    com.armsx2.ui.common.PadModal(
        key = "game-categories",
        onDismiss = onDismiss,
        alignment = Alignment.BottomCenter,
    ) {
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 2.dp,
        ) {
            Column(
                Modifier.fillMaxWidth().heightIn(max = 520.dp).verticalScroll(rememberScrollState())
                    .padding(start = 20.dp, end = 20.dp, top = 20.dp, bottom = 24.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Text(
                    str("games.categories.title"),
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.onSurface,
                )
                Text(
                    game.displayTitle(com.armsx2.EnglishTitles.enabled.value),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )

                if (names.isEmpty()) {
                    Text(
                        str("games.categories.none"),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    Text(
                        str("games.categories.subtitle"),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    names.forEach { name ->
                        val checked = com.armsx2.GameCategories.contains(name, key)
                        Row(
                            Modifier
                                .fillMaxWidth()
                                .clip(RoundedCornerShape(12.dp))
                                .controllerFocusable("category-$name", RoundedCornerShape(12.dp),
                                    onConfirm = { com.armsx2.GameCategories.setMembership(name, key, !checked) })
                                .clickable { com.armsx2.GameCategories.setMembership(name, key, !checked) }
                                .padding(vertical = 6.dp, horizontal = 4.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            androidx.compose.material3.Checkbox(
                                checked = checked,
                                onCheckedChange = { com.armsx2.GameCategories.setMembership(name, key, it) },
                            )
                            Spacer(Modifier.width(8.dp))
                            Text(
                                name,
                                Modifier.weight(1f),
                                color = MaterialTheme.colorScheme.onSurface,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }

                HorizontalDivider(color = MaterialTheme.colorScheme.outline.copy(alpha = 0.3f))

                // Creating from here also files THIS game into it — that is invariably why
                // someone types a new category name while looking at a game.
                Row(verticalAlignment = Alignment.CenterVertically) {
                    androidx.compose.material3.OutlinedTextField(
                        value = newName,
                        onValueChange = { newName = it },
                        singleLine = true,
                        label = { Text(str("games.categories.newHint")) },
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(Modifier.width(8.dp))
                    androidx.compose.material3.TextButton(
                        enabled = newName.isNotBlank(),
                        onClick = {
                            val trimmed = newName.trim()
                            com.armsx2.GameCategories.create(trimmed)
                            com.armsx2.GameCategories.setMembership(trimmed, key, true)
                            newName = ""
                        },
                    ) { Text(str("games.categories.add")) }
                }
            }
        }
    }
}

@Composable
private fun GameMenuAction(
    glyph: String,
    label: String,
    id: String,
    trailing: String? = null,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        modifier = Modifier
            .fillMaxWidth()
            .controllerFocusable(controllerId = id, shape = RoundedCornerShape(18.dp), onConfirm = onClick),
        shape = RoundedCornerShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.45f)),
    ) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            Text(glyph, color = MaterialTheme.colorScheme.primary, fontSize = 20.sp)
            Text(label, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            trailing?.let {
                Text(
                    it,
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.primary,
                )
            }
        }
    }
}

@Composable
private fun LibraryOverflowMenu(
    expanded: Boolean,
    selectedSort: HomeSort,
    use3dCovers: Boolean,
    showGridNames: Boolean,
    customNames: Boolean,
    englishTitles: Boolean,
    showHidden: Boolean,
    arcadeOnly: Boolean,
    hasCustomBackground: Boolean,
    onDismiss: () -> Unit,
    onOpenNavigation: () -> Unit,
    onSort: (HomeSort) -> Unit,
    onToggleCoverStyle: () -> Unit,
    onToggleGridNames: () -> Unit,
    onToggleCustomNames: () -> Unit,
    onToggleEnglishTitles: () -> Unit,
    onToggleShowHidden: () -> Unit,
    onToggleArcadeOnly: () -> Unit,
    onChooseBackground: () -> Unit,
    onClearBackground: () -> Unit,
    onExitApp: () -> Unit,
    anchor: androidx.compose.ui.geometry.Offset,
) {
    fun closeThen(action: () -> Unit) {
        onDismiss()
        action()
    }

    if (!expanded) return
    // Anchored under its own ⋮ button, so it still reads as that button's menu rather than a
    // prompt about the whole screen. Was a DropdownMenu, which is its own focused Android
    // window and therefore had no controller route to any of these rows.
    com.armsx2.ui.common.PadModal(
        key = "library-overflow",
        onDismiss = onDismiss,
        anchor = anchor,
        // A menu belonging to one button should not black out the library behind it.
        scrimAlpha = 0.32f,
    ) {
      Surface(
        modifier = Modifier.widthIn(min = 320.dp, max = 380.dp),
        shape = RoundedCornerShape(22.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 8.dp,
        shadowElevation = 14.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.42f)),
      ) {
        // Plain Column, never Lazy — the registry only sees composed rows.
        Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) {
        Text(
            text = str("games.section.library"),
            modifier = Modifier.padding(horizontal = 18.dp, vertical = 10.dp),
            style = MaterialTheme.typography.labelLarge,
            color = MaterialTheme.colorScheme.primary,
            fontWeight = FontWeight.Bold,
        )
        LibraryOverflowItem(
            glyph = "A–Z",
            label = str("games.overflow.sortTitle"),
            selected = selectedSort == HomeSort.Title,
        ) {
            closeThen { onSort(HomeSort.Title) }
        }
        LibraryOverflowItem(
            glyph = "⇅",
            label = str("games.overflow.sortRecent"),
            selected = selectedSort == HomeSort.RecentlyPlayed,
        ) {
            closeThen { onSort(HomeSort.RecentlyPlayed) }
        }
        OverflowSeparator()
        Text(
            text = str("games.section.memcardCovers"),
            modifier = Modifier.padding(horizontal = 18.dp, vertical = 10.dp),
            style = MaterialTheme.typography.labelLarge,
            color = MaterialTheme.colorScheme.primary,
            fontWeight = FontWeight.Bold,
        )
        run {
            val coversCtx = androidx.compose.ui.platform.LocalContext.current
            remember { com.armsx2.memcard.MemcardCovers.load() }
            val on = com.armsx2.memcard.MemcardCovers.enabled.value
            val animated = com.armsx2.memcard.MemcardCovers.animate.value
            LibraryOverflowItem(
                glyph = "▤",
                label = str("games.overflow.memcardCovers"),
                trailing = when {
                    !on -> str("common.off")
                    animated -> str("games.overflow.memcardCovers.animated")
                    else -> str("games.overflow.memcardCovers.still")
                },
            ) {
                closeThen {
                    when {
                        !on -> {
                            com.armsx2.memcard.MemcardCovers.setAnimate(true)
                            com.armsx2.memcard.MemcardCovers.setEnabled(coversCtx, true)
                        }
                        animated -> com.armsx2.memcard.MemcardCovers.setAnimate(false)
                        else -> com.armsx2.memcard.MemcardCovers.setEnabled(coversCtx, false)
                    }
                }
            }
        }
        LibraryOverflowItem(
            glyph = "🏛",
            label = str("games.overflow.iconViewer"),
            iconRes = com.armsx2.R.drawable.ic_museum,
        ) {
            closeThen { MemcardIconViewerState.open.value = true }
        }
        // Spin or No spin: whether moving icons turn, in the library, the Icon Museum and the
        // screensaver. Their own animations play either way.
        run {
            val spin = com.armsx2.memcard.MemcardCovers.spin.value
            LibraryOverflowItem(
                glyph = "↻",
                label = str("games.overflow.iconMotion"),
                trailing = if (spin) str("games.overflow.iconMotion.spin") else str("games.overflow.iconMotion.noSpin"),
            ) {
                closeThen { com.armsx2.memcard.MemcardCovers.setSpin(!spin) }
            }
        }
        run {
            remember { LibraryScreensaver.load() }
            LibraryOverflowItem(
                glyph = "☾",
                label = str("games.overflow.screensaver"),
                trailing = if (LibraryScreensaver.enabled.value) {
                    str("screensaver.minutes").replace("%d", LibraryScreensaver.minutes.intValue.toString())
                } else str("common.off"),
            ) {
                closeThen { MemcardIconViewerState.screensaver.value = true }
            }
        }
        // Online Icons: PS2IODB's icons to browse and download; the row shows how far a download
        // is, else how many are on the device.
        run {
            val onlineStatus = com.armsx2.memcard.OnlineIcons.status.value
            val onlineCount = remember(com.armsx2.memcard.OnlineIcons.generation.intValue) { com.armsx2.memcard.OnlineIcons.installedHashes().size }
            LibraryOverflowItem(
                glyph = "⇩",
                label = str("games.overflow.onlineIcons"),
                trailing = when {
                    onlineStatus is com.armsx2.memcard.OnlineIcons.Status.Working && onlineStatus.total > 0 ->
                        "${(onlineStatus.done * 100 / onlineStatus.total).toInt()}%"
                    onlineCount > 0 -> "%,d".format(onlineCount)
                    else -> null
                },
                iconRes = com.armsx2.R.drawable.ic_download,
            ) {
                closeThen { MemcardIconViewerState.online.value = true }
            }
        }
        LibraryOverflowItem(glyph = "?", label = str("games.overflow.memcardInfo")) {
            closeThen { MemcardIconViewerState.info.value = true }
        }
        OverflowSeparator()
        LibraryOverflowItem(
            glyph = if (use3dCovers) "3D" else "2D",
            label = str("games.overflow.coverStyle"),
            trailing = if (use3dCovers) "3D" else "2D",
        ) {
            closeThen(onToggleCoverStyle)
        }
        LibraryOverflowItem(
            glyph = "Aa",
            label = str("games.overflow.customNames"),
            trailing = if (customNames) str("common.on") else str("common.off"),
        ) {
            closeThen(onToggleCustomNames)
        }
        // Cover region: show another region's box art. Cycles Disc -> USA -> Europe -> Japan.
        // The lookup needs the GameDB index, so building it is kicked off the first time anyone
        // leaves "Disc" — a user who never touches this never pays for the parse.
        run {
            val regionCtx = androidx.compose.ui.platform.LocalContext.current
            val r = com.armsx2.CoverRegionIndex.region.intValue
            LibraryOverflowItem(
                glyph = "A/あ",
                label = str("games.overflow.coverRegion"),
                trailing = str(
                    when (r) {
                        1 -> "games.overflow.coverRegion.usa"
                        2 -> "games.overflow.coverRegion.eur"
                        3 -> "games.overflow.coverRegion.jpn"
                        else -> "games.overflow.coverRegion.disc"
                    },
                ),
            ) {
                closeThen {
                    val next = (r + 1) % 4
                    com.armsx2.CoverRegionIndex.set(next)
                    if (next != 0) com.armsx2.CoverRegionIndex.ensureBuilt(regionCtx)
                }
            }
        }
        // Where covers come from (#1086): xlenore's, or another repository or address.
        run {
            val source = com.armsx2.CoverSource.custom.value
            LibraryOverflowItem(
                glyph = "\u2193",
                label = str("covers.source"),
                trailing = source.ifEmpty { str("covers.source.default") }.let { if (it.length > 20) it.take(19) + "\u2026" else it },
            ) {
                closeThen { com.armsx2.CoverSource.editing.value = true }
            }
        }
        LibraryOverflowItem(
            glyph = "A/あ",
            label = str("games.overflow.englishTitles"),
            trailing = if (englishTitles) str("common.on") else str("common.off"),
        ) {
            closeThen(onToggleEnglishTitles)
        }
        LibraryOverflowItem(
            glyph = "◍",
            label = str("games.overflow.showHidden"),
            trailing = if (showHidden) str("common.on") else str("common.off"),
        ) {
            closeThen(onToggleShowHidden)
        }
        // Only the arcade games (Namco System 246/256), or every game; the drawer's red arcade logo,
        // in its own colour.
        LibraryOverflowItem(
            glyph = "◍",
            label = str("games.overflow.arcadeOnly"),
            trailing = if (arcadeOnly) str("common.on") else str("common.off"),
            iconRes = com.armsx2.R.drawable.ic_arcade,
            iconTint = Color.Unspecified,
        ) {
            closeThen(onToggleArcadeOnly)
        }
        OverflowSeparator()
        LibraryOverflowItem("▧", str("games.background.choose")) {
            closeThen(onChooseBackground)
        }
        if (hasCustomBackground) {
            LibraryOverflowItem("×", str("games.background.clear")) {
                closeThen(onClearBackground)
            }
        }
        OverflowSeparator()
        // Exit, back where it used to live. It moved to the drawer, which put it below every other
        // destination -- so quitting, one of the most frequent things anyone does here, meant
        // opening the drawer and scrolling to the bottom every time (issue #460, and shinobumaehara
        // is right that frequency should decide placement). It stays in the drawer too; this is the
        // short path, not a replacement.
        //
        // The confirmation is the point of the row and travels with it: quitting mid-session
        // without one loses whatever is not saved.
        // onExitApp was still a parameter and its confirmation dialog was still wired up — only
        // the row that reached them had been removed. So this restores the item, not the feature.
        LibraryOverflowItem(
            glyph = "⏻",
            label = str("games.toolbar.exit"),
            iconRes = com.armsx2.R.drawable.ic_power,
            iconTint = Color(0xFFE60012),
        ) {
            closeThen(onExitApp)
        }
        }
      }
    }
}

@Composable
private fun OverflowSeparator() {
    androidx.compose.material3.HorizontalDivider(
        modifier = Modifier.padding(horizontal = 18.dp, vertical = 6.dp),
        color = MaterialTheme.colorScheme.outline.copy(alpha = 0.30f),
    )
}

@Composable
private fun LibraryOverflowItem(
    glyph: String,
    label: String,
    selected: Boolean = false,
    trailing: String? = null,
    // A real drawable instead of a text glyph. Exit needs this: the power symbol (U+23FB) is not
    // in the bundled font and rendered as a tofu box. Null keeps the glyph path for every other row.
    iconRes: Int? = null,
    iconTint: Color? = null,
    onClick: () -> Unit,
) {
    DropdownMenuItem(
        text = {
            Text(
                text = label,
                fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                maxLines = 2,
                lineHeight = 20.sp,
                overflow = TextOverflow.Ellipsis,
            )
        },
        onClick = onClick,
        leadingIcon = {
            Surface(
                modifier = Modifier.size(34.dp),
                shape = RoundedCornerShape(11.dp),
                color = if (selected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant,
            ) {
                Box(contentAlignment = Alignment.Center) {
                    if (iconRes != null) {
                        androidx.compose.material3.Icon(
                            painter = androidx.compose.ui.res.painterResource(iconRes),
                            contentDescription = null,
                            tint = iconTint ?: MaterialTheme.colorScheme.onSurface,
                            modifier = Modifier.size(19.dp),
                        )
                    } else {
                        Text(
                            text = glyph,
                            fontSize = if (glyph.length > 2) 11.sp else 17.sp,
                            fontWeight = FontWeight.Bold,
                            color = if (selected) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface,
                        )
                    }
                }
            }
        },
        trailingIcon = {
            when {
                selected -> Text("✓", color = MaterialTheme.colorScheme.primary, fontWeight = FontWeight.Bold)
                trailing != null -> Text(trailing, color = MaterialTheme.colorScheme.onSurfaceVariant, fontWeight = FontWeight.Bold)
            }
        },
        modifier = Modifier
            .padding(horizontal = 6.dp)
            // Labels are unique within this menu, so they make stable ids without threading an
            // extra argument through all twelve call sites.
            .controllerFocusable(
                controllerId = "library-overflow:$label",
                shape = RoundedCornerShape(12.dp),
                onConfirm = onClick,
            ),
    )
}

private enum class EmptyLibraryReason { Searching, NoFolders, Filtered, ScanFailed, NoGames }

private fun LazyGridScope.emptyLibrary(reason: EmptyLibraryReason) {
    item(span = { GridItemSpan(maxLineSpan) }) {
        val (title, message) = when (reason) {
            EmptyLibraryReason.Searching -> str("games.search.placeholder") to str("games.search.hint")
            EmptyLibraryReason.NoFolders -> str("games.empty.noFolders.title") to str("games.empty.noFolders.body")
            EmptyLibraryReason.Filtered -> str("games.empty.noGames.title") to str("games.empty.filtered.body")
            EmptyLibraryReason.ScanFailed -> str("games.empty.noGames.title") to str("games.empty.scanFailed.body")
            EmptyLibraryReason.NoGames -> str("games.empty.noGames.title") to str("games.empty.noGames.body")
        }
        val showSetup = reason != EmptyLibraryReason.Searching && reason != EmptyLibraryReason.Filtered
        EmptyState(
            title = title,
            message = message,
            actionLabel = if (showSetup) str("games.toolbar.setup") else null,
            onAction = if (showSetup) MainActivityRuntime::reopenSetup else null,
            modifier = Modifier.fillMaxWidth().height(260.dp),
        )
    }
}

/** Arcade games only, and the library has none to show: says so, and offers the way back to every game. */
private fun LazyGridScope.arcadeOnlyEmpty(onShowAll: () -> Unit) {
    item(span = { GridItemSpan(maxLineSpan) }) {
        EmptyState(
            title = str("games.empty.arcade.title"),
            message = str("games.empty.arcade.body"),
            actionLabel = str("games.empty.arcade.showAll"),
            onAction = onShowAll,
            modifier = Modifier.fillMaxWidth().height(260.dp),
        )
    }
}

/** Whether grid and shelf covers carry their game's name: when "Name on grid" is on, and always
 *  under Memory Card Covers, where an icon tells less than box art about which game it is. */
private fun coverNames(): Boolean = GridLabels.show.value || com.armsx2.memcard.MemcardCovers.enabled.value

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun GameGridCard(
    game: GameInfo,
    selected: Boolean,
    onSelect: () -> Unit,
    onLaunch: () -> Unit,
    onDetails: () -> Unit,
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .combinedClickable(onClick = { onSelect(); onLaunch() }, onLongClick = onDetails),
    ) {
        GameCover(
            game,
            Modifier
                .fillMaxWidth()
                .aspectRatio(coverAspectRatio())
                .coverFrame(selected, 2.dp, MaterialTheme.colorScheme.primary, memcard = showsMemcardCover(game)),
        )
        if (coverNames()) {
            Spacer(Modifier.height(4.dp))
            Text(
                game.displayTitle(EnglishTitles.enabled.value),
                style = MaterialTheme.typography.labelSmall,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.padding(horizontal = 2.dp),
            )
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun GameListCard(game: GameInfo, selected: Boolean, onClick: () -> Unit, onDetails: () -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth().combinedClickable(onClick = onClick, onLongClick = onDetails),
        shape = RoundedCornerShape(15.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = LibraryChromePreferences.libraryOpacity.value / 100f),
        // Same contrast problem as coverFrame: primary-on-themed-background disappears when the
        // two share a hue. A thicker stroke blended toward inverseSurface keeps it readable on
        // any theme without abandoning the accent colour entirely.
        border = BorderStroke(
            if (selected) 3.dp else 1.dp,
            if (selected)
                lerp(MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.inverseSurface, 0.35f)
            else MaterialTheme.colorScheme.outline.copy(alpha = 0.42f),
        ),
    ) {
        Row(Modifier.padding(7.dp), verticalAlignment = Alignment.CenterVertically) {
            GameCover(game, Modifier.width(54.dp).aspectRatio(coverAspectRatio()))
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(game.displayTitle(EnglishTitles.enabled.value), style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                // The file name, so two dumps of one game (a hack, a beta, another revision) read
                // differently. Left out when it only repeats the title, as for a game named after
                // its file.
                game.fileName?.takeIf { !it.substringBeforeLast('.').equals(game.title, ignoreCase = true) }?.let { name ->
                    Text(
                        name,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Spacer(Modifier.height(5.dp))
                GameMetadata(game)
            }
            Text("▶", color = MaterialTheme.colorScheme.primary, modifier = Modifier.padding(10.dp))
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun RecentGameCard(game: GameInfo, selected: Boolean = false, onClick: () -> Unit, onDetails: () -> Unit) {
    Column(
        modifier = Modifier
            .width(102.dp)
            .combinedClickable(onClick = onClick, onLongClick = onDetails),
    ) {
        GameCover(
            game,
            Modifier.fillMaxWidth().aspectRatio(coverAspectRatio())
                .coverFrame(selected, 2.5.dp, Color(0xFF3DA5FF), memcard = showsMemcardCover(game)),
        )
        Spacer(Modifier.height(5.dp))
        Text(game.displayTitle(EnglishTitles.enabled.value), style = MaterialTheme.typography.labelMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun GameMetadata(game: GameInfo) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(5.dp)) {
        StatusChip(game.extension.ifBlank { game.platform.key.uppercase() })
        game.regionFlag?.let { Text(it, fontSize = 13.sp) }
        if (game.compatibility > 0) {
            Text("★".repeat(game.compatibility), color = Color(0xFFFFC857), fontSize = 9.sp, maxLines = 1)
        }
        // Playtime and last-known achievement progress, shown only when there is something to show
        // so an untouched library looks exactly as before. Playtime is app-side per serial; the
        // achievement counts are whatever the game last reported while running (the core cannot be
        // asked about a game it has not loaded).
        val rev = com.armsx2.PlayTime.revision.value
        val played = remember(game.serial, rev) {
            com.armsx2.PlayTime.formatPlayed(com.armsx2.PlayTime.playedSeconds(game.serial))
        }
        if (played.isNotEmpty()) {
            Text("⏳ $played", color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 11.sp, maxLines = 1)
        }
        val ach = remember(game.serial, rev) { com.armsx2.PlayTime.achievements(game.serial) }
        ach?.let { com.armsx2.ui.common.AchievementProgressLabel(it) }
    }
}

/**
 * Aspect ratio of a cover slot, matched to the artwork actually served.
 *
 * xlenore's 3D case renders are 567x878 (0.646) while the flat 2D scans are 512x736 (0.696). The
 * slot was hardcoded to 0.72 for both, so with ContentScale.Fit the 3D art — being narrower than
 * its slot — sat with transparent margins down each side: the "poorly filled square" that 2D does
 * not show, because 0.696 all but fills 0.72. Reported by Isshin.
 */
@Composable
private fun coverAspectRatio(): Float = if (CoverArtStyle.use3d.value) 0.646f else 0.72f

/**
 * Frame around a cover slot.
 *
 * The idle 1dp frame only makes sense for the flat 2D scans, which fill their slot as a rectangle
 * so the frame hugs the artwork. A 3D case render is transparent around the angled case, so the
 * same frame draws a rounded rectangle through empty space beside it — the stray outline and edge
 * lines reported in grid view. The shelf never showed them because it frames only the selected
 * cover; do the same here, so 3D gets a selection frame and nothing else.
 */
@Composable
/**
 * The selection frame.
 *
 * ★ Two rings, not one. A single ring in [selectedColor] is the theme's primary, and the library
 * background is themed from the same palette — so on a blue theme the highlight was blue on blue
 * and effectively invisible when navigating by controller, which is the only way it is navigated.
 *
 * The outer ring is drawn in a colour derived from the SURFACE rather than the accent, so it
 * contrasts with the background whatever hue the user picked; the accent ring sits inside it and
 * keeps the theme's identity. Whichever of the two the background happens to match, the other one
 * still reads.
 */
private fun Modifier.coverFrame(selected: Boolean, selectedWidth: Dp, selectedColor: Color, memcard: Boolean = false): Modifier {
    // A Memory Card Cover is just the icon, so no idle outline shaped like a cover around it. The
    // selection frame stays: it is how a controller player sees where they are.
    val idle = !CoverArtStyle.use3d.value && !memcard
    val contrast = MaterialTheme.colorScheme.inverseSurface
    return when {
        selected -> this
            .border(selectedWidth + 2.dp, contrast, RoundedCornerShape(13.dp))
            .border(selectedWidth, selectedColor, RoundedCornerShape(12.dp))
        idle -> this.border(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.42f), RoundedCornerShape(12.dp))
        else -> this
    }
}

/** This game's tile shows a Memory Card Cover (the feature is on, it has a save icon, and no cover
 *  set by hand outranks it). */
@Composable
private fun showsMemcardCover(game: GameInfo): Boolean {
    if (!com.armsx2.memcard.MemcardCovers.enabled.value) return false
    val generation = com.armsx2.memcard.MemcardCovers.generation.intValue
    val customMap = LocalCustomCoverMap.current
    val use3d = CoverArtStyle.use3d.value
    return remember(game.uri, game.serial, customMap, generation, use3d) {
        CustomCovers.matchIn(customMap, game, use3d)?.takeIf(CustomCovers::inCustomFolder) == null &&
            com.armsx2.memcard.MemcardCovers.coverFor(game.serial) != null
    }
}

@Composable
private fun GameCover(
    game: GameInfo,
    modifier: Modifier = Modifier,
    cornerRadius: Dp = 12.dp,
    // Fit (not Crop) everywhere so the whole box art shows — Crop trims the top of
    // covers whose source art is a touch taller than the 0.7 slot.
    contentScale: ContentScale = ContentScale.Fit,
    placeholderText: Boolean = true,
    /** Where a moving Memory Card Cover puts each frame, for a reflection to show. */
    liveOut: MutableState<ImageBitmap?>? = null,
    /** This is a reflection: show those frames rather than a still picture. */
    liveIn: State<ImageBitmap?>? = null,
) {
    val context = LocalContext.current
    // Read the 3D-cover flag explicitly (not just via game.coverUrl, which is
    // skipped when a custom cover wins) so EVERY card — the Recently Played shelf
    // included — is subscribed and re-resolves when the toolbar toggle flips.
    val use3d = CoverArtStyle.use3d.value
    // Same reasoning for Cover Region: game.coverUrl resolves it internally, so nothing here was
    // subscribed to a region change and cards kept their old art until something else happened to
    // recompose them. Both the library-wide setting and the per-game pins are read.
    val coverRegion = com.armsx2.CoverRegionIndex.region.intValue
    val coverPins = com.armsx2.CoverRegionIndex.perGameGeneration.intValue
    val customCoverMap = LocalCustomCoverMap.current
    val custom = remember(game.uri, customCoverMap, CoverArtStyle.use3d.value) { CustomCovers.matchIn(customCoverMap, game) }
    // A save icon from the player's own memory cards, when Memory Card Covers is on. A cover set
    // by hand (covers/custom) still wins; box art is what's left, the covers folder's own first.
    val setByHand = custom?.takeIf(CustomCovers::inCustomFolder)
    val memcardOn = com.armsx2.memcard.MemcardCovers.enabled.value
    val memcardGeneration = com.armsx2.memcard.MemcardCovers.generation.intValue
    val memcard = remember(game.serial, memcardOn, memcardGeneration, setByHand) {
        if (setByHand == null) com.armsx2.memcard.MemcardCovers.coverFor(game.serial) else null
    }
    val model = setByHand ?: memcard ?: custom ?: game.coverUrl
    // In Animated mode a Memory Card Cover moves, as on the console, except while a game is
    // loaded (the library shown over it shouldn't take the game's CPU). The still picture under it
    // is hidden once the first moving frame is up, or the two (both transparent around the icon)
    // would show at once.
    val moving = memcard != null && com.armsx2.memcard.MemcardCovers.animate.value &&
        com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED &&
        // Nothing to see under the screensaver or the Icon Museum, so no frames drawn for it.
        !LibraryScreensaver.showing.value && !MemcardIconViewerState.open.value
    // On the GPU a reflection draws the icon itself (same key, so same clock, moving in step at
    // negligible cost); the software renderer's reflection reuses the tile's frames.
    val gpu = IconGl.available.value
    val animating = moving && (liveIn == null || gpu)
    var animReady by remember(game.serial, animating) { mutableStateOf(false) }
    val mirroring = moving && liveIn != null && !gpu
    var mirrorShown by remember(game.serial, mirroring) { mutableStateOf(false) }
    val request = remember(model, use3d, coverRegion, coverPins) {
        ImageRequest.Builder(context)
            .data(model)
            .size(360, 500)
            .precision(Precision.INEXACT)
            .allowHardware(true)
            .crossfade(false)
            .build()
    }
    Box(modifier.clip(RoundedCornerShape(cornerRadius))) {
        if (model == null) {
            CoverPlaceholder(game.displayTitle(EnglishTitles.enabled.value), game.serial, showText = placeholderText)
        } else {
            // No fill behind the art: 3D box-art PNGs are transparent around the
            // angled case, and any backing shows as a dark/coloured "notch" at the
            // top. Keeping it transparent lets the case sit directly on the shelf.
            SubcomposeAsyncImage(
                model = request,
                contentDescription = game.displayTitle(EnglishTitles.enabled.value),
                modifier = Modifier.fillMaxSize().then(if ((animating && animReady) || mirrorShown) Modifier.alpha(0f) else Modifier),
                contentScale = contentScale,
                loading = { CoverPlaceholder(game.displayTitle(EnglishTitles.enabled.value), game.serial, showText = placeholderText) },
                error = {
                    // A regional cover that isn't in the art repo would otherwise blank a cover the
                    // user already had — reported as "some games lose their covers when switching
                    // regions". Retry with this disc's own serial before giving up.
                    val discUrl = if (custom != null && model == custom) null else game.discCoverUrl
                    if (discUrl != null && discUrl != model) {
                        SubcomposeAsyncImage(
                            model = discUrl,
                            contentDescription = game.displayTitle(EnglishTitles.enabled.value),
                            modifier = Modifier.fillMaxSize(),
                            contentScale = contentScale,
                            loading = { CoverPlaceholder(game.displayTitle(EnglishTitles.enabled.value), game.serial, showText = placeholderText) },
                            error = { CoverPlaceholder(game.displayTitle(EnglishTitles.enabled.value), game.serial, showText = placeholderText) },
                        )
                    } else {
                        CoverPlaceholder(game.displayTitle(EnglishTitles.enabled.value), game.serial, showText = placeholderText)
                    }
                },
            )
            if (animating) {
                game.serial?.let { MemcardAnimatedCover(it, Modifier.matchParentSize(), onFirstFrame = { animReady = true }, live = liveOut) }
            }
            if (mirroring && liveIn != null) {
                MemcardLiveMirror(liveIn, Modifier.matchParentSize(), onShown = { shown -> mirrorShown = shown })
            }
        }
    }
}

@Composable
private fun CoverPlaceholder(title: String, serial: String?, showText: Boolean) {
    Box(
        Modifier.fillMaxSize().background(
            Brush.linearGradient(
                listOf(MaterialTheme.colorScheme.primaryContainer, MaterialTheme.colorScheme.surfaceVariant),
            ),
        ),
        contentAlignment = Alignment.Center,
    ) {
        if (showText) {
            Column(Modifier.padding(8.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = FontWeight.Bold,
                    color = MaterialTheme.colorScheme.onPrimaryContainer,
                    textAlign = TextAlign.Center,
                    maxLines = 4,
                    overflow = TextOverflow.Ellipsis,
                )
                if (!serial.isNullOrBlank()) {
                    Text(
                        text = serial,
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.66f),
                        textAlign = TextAlign.Center,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }
    }
}

/** Vertical focus zones of the library screen, stacked top→bottom. */
enum class HomeZone { Toolbar, Search, Recents, Grid }

object HomeInputController {
    private var owner: HomeViewModel? = null
    private var openMenu: (() -> Unit)? = null
    private var columns = 3
    val scrollVelocity = mutableFloatStateOf(0f)

    // Three vertical zones stacked above the cover grid. The grid itself is
    // data-driven (owner.selectedIndex); the Recently-Played row and the top toolbar
    // (refresh / sort / layout / 2D-3D / background + the leading menu button) sit
    // above it and can't share that index space, so each is its own zone. From the
    // grid's top row, Up steps into Recents (if shown), then Up again into the
    // Toolbar; Down walks back down. Left/Right move within the focused row. A fires
    // the highlighted item. HomeScreen reads `zone` + `toolbarIndex` / `recentIndex`
    // to draw the highlight and registers the toolbar actions + recents launcher.
    val zone = mutableStateOf(HomeZone.Grid)
    val toolbarIndex = mutableIntStateOf(0)
    val recentIndex = mutableIntStateOf(0)
    /** The selector is on Recently Played's Clear All (Up from its row) rather than a game. */
    val clearAllSelected = mutableStateOf(false)
    private var clearAllAction: (() -> Unit)? = null

    fun setClearAll(action: () -> Unit) { clearAllAction = action }
    private var toolbarActions: List<() -> Unit> = emptyList()
    private var recentCount = 0
    private var recentLauncher: ((Int) -> Unit)? = null
    private var searchAvailable = false
    private var searchConfirm: (() -> Unit)? = null
    private var toolbarAtBottom = false

    /** True once the user has actually moved the selector with the controller. The
     *  grid camera-follow is gated on this so a cold app-open rests at the TOP (toolbar
     *  / search / recently-played) instead of the follow snapping the grid to the
     *  initially-selected cover and hiding the whole header. Reset in bind() so each
     *  time the library (re)opens it starts at the top again. */
    var userNavigated = false

    /** Opens the per-game menu for a cover. Registered by HomeScreen because the menu's
     *  visibility is its own composable state, not something this object can hold. */
    private var openGameMenu: ((GameInfo) -> Unit)? = null

    fun bind(viewModel: HomeViewModel, onOpenMenu: () -> Unit, onOpenGameMenu: (GameInfo) -> Unit) {
        openGameMenu = onOpenGameMenu
        owner = viewModel
        openMenu = onOpenMenu
        userNavigated = false
    }

    fun unbind(viewModel: HomeViewModel) {
        if (owner === viewModel) {
            owner = null
            openMenu = null
            openGameMenu = null
            scrollVelocity.floatValue = 0f
            zone.value = HomeZone.Grid
        }
    }

    fun setColumnCount(value: Int) { columns = value.coerceAtLeast(1) }
    fun active(): Boolean = owner != null

    /** HomeScreen registers the toolbar button actions here, in visual left→right
     *  order (leading menu button first). */
    fun setToolbarActions(actions: List<() -> Unit>) { toolbarActions = actions }

    /** HomeScreen registers the currently-shown Recently-Played games (0 when the
     *  shelf is hidden, e.g. while searching). */
    fun setRecents(count: Int, launcher: (Int) -> Unit) {
        recentCount = count
        recentLauncher = launcher
        if (recentIndex.intValue >= count) recentIndex.intValue = (count - 1).coerceAtLeast(0)
        if (count == 0 && zone.value == HomeZone.Recents) zone.value = HomeZone.Grid
    }

    /** HomeScreen registers whether the search field is shown (only once the library
     *  has loaded) and how to focus it — A on the Search zone opens the keyboard. */
    fun setSearchAction(available: Boolean, action: () -> Unit) {
        searchAvailable = available
        searchConfirm = action
        if (!available && zone.value == HomeZone.Search) zone.value = HomeZone.Grid
    }

    /** HomeScreen registers where the view toolbar is drawn (App setting). At the
     *  bottom it's reached by pressing Down off the grid's last row instead of Up. */
    fun setToolbarAtBottom(value: Boolean) { toolbarAtBottom = value }

    /** The chrome zone directly above the grid, honoring which chrome is shown and
     *  whether the toolbar is at the top. Order top→bottom (toolbar-top): Toolbar,
     *  Search, Recents, Grid. When the toolbar is at the bottom it isn't above. */
    private fun zoneAboveGrid(): HomeZone = when {
        recentCount > 0 -> HomeZone.Recents
        searchAvailable && !toolbarAtBottom -> HomeZone.Search
        !toolbarAtBottom && toolbarActions.isNotEmpty() -> HomeZone.Toolbar
        else -> HomeZone.Grid
    }

    fun move(dx: Int, dy: Int): Boolean {
        val viewModel = owner ?: return false
        userNavigated = true
        // The press that switched from touch to the pad shows where the selection is: nothing was
        // highlighted until now, so moving it would start from a spot nobody could see.
        if (com.armsx2.ui.common.PadInput.justActivated) return true
        // Snapshot the highlight so we blip the nav sound only when it actually moves (not when a
        // press runs into an edge).
        val beforeZone = zone.value
        val beforeToolbar = toolbarIndex.intValue
        val beforeRecent = recentIndex.intValue
        val beforeClearAll = clearAllSelected.value
        val beforeSel = viewModel.state.value.selectedIndex
        when (zone.value) {
            HomeZone.Toolbar -> when {
                // Toolbar at top: Down descends into the chrome/grid. At bottom: Up
                // returns to the grid.
                !toolbarAtBottom && dy > 0 -> zone.value = when {
                    searchAvailable -> HomeZone.Search
                    recentCount > 0 -> HomeZone.Recents
                    else -> HomeZone.Grid
                }
                toolbarAtBottom && dy < 0 -> zone.value = if (searchAvailable) HomeZone.Search else HomeZone.Grid
                dx != 0 && toolbarActions.isNotEmpty() ->
                    toolbarIndex.intValue = (toolbarIndex.intValue + dx).coerceIn(0, toolbarActions.lastIndex)
            }
            // With the toolbar at the bottom the search sits above it, below the grid.
            HomeZone.Search -> if (toolbarAtBottom) when {
                dy < 0 -> zone.value = HomeZone.Grid
                dy > 0 -> if (toolbarActions.isNotEmpty()) zone.value = HomeZone.Toolbar
            } else when {
                dy < 0 -> if (toolbarActions.isNotEmpty()) zone.value = HomeZone.Toolbar
                dy > 0 -> zone.value = if (recentCount > 0) HomeZone.Recents else HomeZone.Grid
            }
            // Clear All sits above the row: Up from a game reaches it, Down goes back.
            HomeZone.Recents -> if (clearAllSelected.value) when {
                dy > 0 -> clearAllSelected.value = false
                dy < 0 -> {
                    val above = when {
                        searchAvailable && !toolbarAtBottom -> HomeZone.Search
                        !toolbarAtBottom && toolbarActions.isNotEmpty() -> HomeZone.Toolbar
                        else -> HomeZone.Recents
                    }
                    if (above != HomeZone.Recents) {
                        clearAllSelected.value = false
                        zone.value = above
                    }
                }
            } else when {
                dy < 0 && clearAllAction != null -> clearAllSelected.value = true
                dy < 0 -> zone.value = when {
                    searchAvailable && !toolbarAtBottom -> HomeZone.Search
                    !toolbarAtBottom && toolbarActions.isNotEmpty() -> HomeZone.Toolbar
                    else -> HomeZone.Recents
                }
                dy > 0 -> zone.value = HomeZone.Grid
                dx != 0 && recentCount > 0 ->
                    recentIndex.intValue = (recentIndex.intValue + dx).coerceIn(0, recentCount - 1)
            }
            HomeZone.Grid -> when {
                dx != 0 -> viewModel.moveSelection(dx)
                // On the top row (any game in it, not only the first) Up goes to the chrome above.
                // It used to move first and only climb when nothing moved, but from the top row's
                // second game the move was clamped to the first game, so the selector slid left
                // instead of reaching Recently Played.
                dy < 0 -> {
                    if (viewModel.state.value.selectedIndex < columns) {
                        if (zoneAboveGrid() != HomeZone.Grid) zone.value = zoneAboveGrid()
                    } else {
                        viewModel.moveSelection(-columns)
                    }
                }
                // Down: climb a row; if it didn't move we're on the last row → step into
                // the bottom toolbar (only when the toolbar is drawn there).
                dy > 0 -> {
                    val before = viewModel.state.value.selectedIndex
                    viewModel.moveSelection(columns)
                    if (viewModel.state.value.selectedIndex == before && toolbarAtBottom) {
                        if (searchAvailable) zone.value = HomeZone.Search
                        else if (toolbarActions.isNotEmpty()) zone.value = HomeZone.Toolbar
                    }
                }
            }
        }
        // Coming into the Recently Played zone lands on its games, not on Clear All.
        if (zone.value != HomeZone.Recents || beforeZone != HomeZone.Recents) clearAllSelected.value = false
        if (zone.value != beforeZone || toolbarIndex.intValue != beforeToolbar ||
            recentIndex.intValue != beforeRecent || clearAllSelected.value != beforeClearAll ||
            viewModel.state.value.selectedIndex != beforeSel
        ) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        return true
    }

    fun confirm(): Boolean {
        val viewModel = owner ?: return false
        // As in move(): a first press only shows the selection, so it cannot launch a game that
        // was never highlighted.
        if (com.armsx2.ui.common.PadInput.justActivated) return true
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SELECT)
        when (zone.value) {
            HomeZone.Toolbar -> toolbarActions.getOrNull(toolbarIndex.intValue)?.invoke()
            HomeZone.Search -> searchConfirm?.invoke()
            HomeZone.Recents -> if (clearAllSelected.value) clearAllAction?.invoke() else recentLauncher?.invoke(recentIndex.intValue)
            HomeZone.Grid -> {
                val game = viewModel.selectedGame() ?: return false
                viewModel.launch(game)
            }
        }
        return true
    }

    /** X (Square) on the highlighted cover: open its menu — the controller equivalent of a
     *  long-press, and the same menu touch gets. It replaced a direct jump to that game's
     *  settings, which reached exactly one of the menu's rows and hid the other five (per-game
     *  BIOS, pin to launcher, hide, drop from Recents, play) from anyone without a touchscreen.
     *  Settings is still one press away, as the second row. */
    fun openSelectedGameMenu(): Boolean {
        val game = owner?.selectedGame() ?: return false
        val open = openGameMenu ?: return false
        open(game)
        return true
    }

    fun scroll(velocity: Float): Boolean {
        if (owner == null) return false
        scrollVelocity.floatValue = if (abs(velocity) > 0.08f) velocity.coerceIn(-1f, 1f) else 0f
        return true
    }

    fun back(): Boolean {
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.BACK)
        // B in the Recents / Toolbar zone drops back to the grid; on the grid it
        // opens the nav drawer.
        if (zone.value != HomeZone.Grid) {
            zone.value = HomeZone.Grid
            return true
        }
        openMenu?.invoke() ?: return false
        return true
    }

    /** Cycle the library layout Grid → List → Shelf (bound to R1). Gives the
     *  controller direct access to all three view modes without needing to reach
     *  the touch-only toolbar toggle. */
    fun cycleLayout(): Boolean {
        val viewModel = owner ?: return false
        viewModel.toggleLayout()
        return true
    }

    /** Cycle the library sort order (bound to L1). */
    fun cycleSort(): Boolean {
        val viewModel = owner ?: return false
        val entries = HomeSort.entries
        val next = entries[(viewModel.state.value.sort.ordinal + 1) % entries.size]
        viewModel.setSort(next)
        return true
    }
}

// -- vivi's shelf library layout — covers standing on vivi's plank PNGs (frosted
//    for All Games, navy for Now Playing). Each cover sits seated on the plank's
//    top face (back-of-centre, like a book on a shelf) with shelf surface visible
//    in front of it, and a faint mirror reflection on that surface. --

@Composable
private fun GameShelf(
    games: List<GameInfo>,
    shelfRes: Int,
    coverWidth: Dp,
    scroll: Boolean,
    onLaunch: (GameInfo) -> Unit,
    onDetails: (GameInfo) -> Unit = {},
    modifier: Modifier = Modifier,
    slotsPerRow: Int = games.size,
    // Controller selection highlight: the global visibleGames index that's selected,
    // and this shelf row's first global index. -1 = nothing selected on this shelf.
    selectedIndex: Int = -1,
    startIndex: Int = 0,
) {
    val coverHeight = coverWidth / 0.7f
    // Slimmer plank to match bagas's slimmer frosted-shelf PNG (2903×200).
    val plankHeight = 84.dp
    // How far below the plank's back (top) edge the cover base sits — small, so the
    // cover rests toward the BACK of the top face with plenty of shelf in front of
    // it (not perched on the front edge). Scaled with the slimmer plank.
    val surfaceInset = 16.dp
    val reflectionHeight = coverHeight * 0.18f
    // Covers + reflection are top-anchored; the box is tall enough that the cover
    // base lands on the top face and the reflection lays over the shelf in front.
    // "Name on grid" also labels shelf covers (previously only the flat grid honoured it) — reserve
    // a line under the reflection for the title so it isn't clipped by the plank.
    val nameHeight = if (coverNames()) 18.dp else 0.dp
    val rowHeight = coverHeight + reflectionHeight + nameHeight
    Box(modifier.fillMaxWidth().height(coverHeight + plankHeight - surfaceInset + nameHeight)) {
        Image(
            painter = painterResource(shelfRes),
            contentDescription = null,
            // The shelf PNG carries a ~1.1% transparent/faded margin on each side, so
            // when stretched full-width its *visible* plank edge sits ~11dp inset while
            // the first/last covers reach the screen edge — making them overhang the
            // shelf's faded end. Scale the plank out ~5% horizontally so its solid
            // surface bleeds to (past) the screen edges and the covers sit on it.
            modifier = Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(plankHeight)
                .graphicsLayer { scaleX = 1.05f },
            contentScale = ContentScale.FillBounds,
        )
        if (scroll) {
            // Controller selection must drive the same blue highlight the non-scroll
            // path draws, and keep the selected cover on-screen — without this the
            // Recently-Played shelf (scroll = true) showed NO highlight, so it looked
            // like the controller couldn't select it.
            val rowState = rememberLazyListState()
            LaunchedEffect(selectedIndex) {
                val local = selectedIndex - startIndex
                if (local in games.indices) rowState.animateScrollToItem(local)
            }
            LazyRow(
                state = rowState,
                modifier = Modifier.align(Alignment.TopStart).fillMaxWidth().height(rowHeight),
                // 12dp start so the first cover lines up with the section header.
                contentPadding = PaddingValues(horizontal = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(16.dp),
            ) {
                itemsIndexed(games, key = { _, g -> "shelfcard_${shelfRes}_${g.uri}" }) { index, game ->
                    ShelfGameCard(
                        game, coverWidth, reflectionHeight,
                        selected = startIndex + index == selectedIndex,
                        onLaunch = onLaunch,
                        onDetails = onDetails,
                    )
                }
            }
        } else {
            // Covers laid left-to-right at their full-row positions. SpaceBetween
            // pins the first cover to the left padding (aligned with the section
            // header) and spreads the row across the shelf width. A short trailing
            // row is padded with invisible spacers so its covers stay packed on the
            // left in sequence instead of sprawling across the whole shelf.
            Row(
                modifier = Modifier.align(Alignment.TopStart).fillMaxWidth().height(rowHeight).padding(horizontal = 12.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                games.forEachIndexed { i, game ->
                    ShelfGameCard(game, coverWidth, reflectionHeight, selected = startIndex + i == selectedIndex, onLaunch = onLaunch, onDetails = onDetails)
                }
                repeat((slotsPerRow - games.size).coerceAtLeast(0)) {
                    Spacer(Modifier.width(coverWidth))
                }
            }
        }
    }
}

@Composable
private fun ShelfGameCard(game: GameInfo, width: Dp, reflectionHeight: Dp, selected: Boolean = false, onLaunch: (GameInfo) -> Unit, onDetails: (GameInfo) -> Unit = {}) {
    // Long-press opens the game context menu (per-game settings, hide, etc.) — same as the grid /
    // list / recents cards. Without this the shelf layout had no way to reach per-game settings.
    Column(modifier = Modifier.width(width).combinedClickable(onClick = { onLaunch(game) }, onLongClick = { onDetails(game) })) {
        // A moving Memory Card Cover's frames, shared with its reflection.
        val live = remember(game.serial) { mutableStateOf<ImageBitmap?>(null) }
        // Square corners in shelf view — rounding fought the 3D box-art edges. The
        // grid/cover view keeps rounded corners (GameCover's 12.dp default).
        // ContentScale.Fit shows the WHOLE cover — Crop was trimming the top off the
        // large standing covers.
        GameCover(
            game,
            Modifier.fillMaxWidth().aspectRatio(0.7f)
                .then(
                    if (selected)
                        Modifier.border(2.5.dp, Color(0xFF3DA5FF), RoundedCornerShape(4.dp))
                    else Modifier,
                ),
            cornerRadius = 0.dp,
            contentScale = ContentScale.Fit,
            liveOut = live,
        )
        // A faint mirror of the cover on the shelf surface just in front of it.
        // clipToBounds keeps it to reflectionHeight — without it the full flipped
        // cover renders and bleeds down onto the row below.
        Box(Modifier.fillMaxWidth().height(reflectionHeight).clipToBounds()) {
            GameCover(
                game,
                Modifier.fillMaxWidth().aspectRatio(0.7f)
                    .graphicsLayer { scaleY = -1f; alpha = 0.18f },
                cornerRadius = 0.dp,
                contentScale = ContentScale.Fit,
                placeholderText = false,
                liveIn = live,
            )
            // Fade the reflection out toward the front of the shelf.
            Box(Modifier.matchParentSize().background(Brush.verticalGradient(listOf(Color.Transparent, Color(0x55000000)))))
        }
        // Title under the cover when "Name on grid" is on, and always under Memory Card Covers
        // (see coverNames).
        if (coverNames()) {
            Text(
                game.displayTitle(EnglishTitles.enabled.value),
                style = MaterialTheme.typography.labelSmall,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                textAlign = TextAlign.Center,
                modifier = Modifier.fillMaxWidth().padding(horizontal = 2.dp),
            )
        }
    }
}

