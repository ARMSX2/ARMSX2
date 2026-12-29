package com.armsx2.ui.ps2

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.blur
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.memcard.MemcardCovers
import com.armsx2.ui.home.AnimatedPs2Icon
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** The console's colours, as its menus draw them. */
internal object Ps2Colors {
    val Selected = Color(0xFF3CDCFF)
    val Unselected = Color(0xFF585858)
    val Title = Color(0xFFF0E000)
    val Text = Color(0xFFE0E0E0)
    val Dim = Color(0xFFA0A0A0)
    val Choice = Color(0xFF4898FF)
}

/**
 * Menu Style, System Configuration's first setting: its lists show several settings at once, the
 * chosen one in the middle (List, the default), or one at a time as the console shows them (Original).
 */
internal object Ps2ListStyle {
    private const val KEY = "ps2.sysconf.list"

    val list = androidx.compose.runtime.mutableStateOf(
        runCatching { com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean(KEY, true) }.getOrDefault(true),
    )

    fun set(on: Boolean) {
        list.value = on
        runCatching { com.armsx2.runtime.MainActivityRuntime.prefs.edit().putBoolean(KEY, on).apply() }
    }
}

/** PS2 Mode past its main menu: the open list, and what pad presses do to it. */
object Ps2Ui {
    val controller = Ps2Controller()

    /** True when PS2 Mode's own screens (not the GL main menu) take the pad. */
    fun takesPad(): Boolean = controller.levels.isNotEmpty() || controller.dialog != null || controller.options != null ||
        controller.editing != null || controller.progress != null

    /**
     * How many of PS2 Mode's screen hosts are composed (the menus, the in-game menu). While one is,
     * the app's prompts and notes go to PS2 Mode's dialog and notices instead of their own look.
     */
    val drawing = androidx.compose.runtime.mutableIntStateOf(0)

    /** True while an app screen is up in a panel: its own controls take the pad then. */
    fun panelOpen(): Boolean = com.armsx2.navigation.UiNavigator.route.value != com.armsx2.navigation.AppRoute.Home

    /**
     * When the Browser was opened from the main menu, after the orbs flew (System.nanoTime): it
     * fades up from black as the BIOS's does. 0 otherwise.
     */
    @Volatile var browserEntry = 0L

    /**
     * A memory card being flown into from the Browser's cards (System.nanoTime), and its place in
     * the list; 0 when none. Its saves open when the flight is over ([cardEntry] then).
     */
    var cardOpening by androidx.compose.runtime.mutableLongStateOf(0L)
    var cardOpeningIndex by androidx.compose.runtime.mutableIntStateOf(-1)
    internal var cardOpeningNode: Ps2Node? = null
    @Volatile var cardEntry = 0L

    /** A card being flown back out of to the Browser's cards (System.nanoTime), and its place; 0 when none. */
    var cardClosing by androidx.compose.runtime.mutableLongStateOf(0L)
    var cardClosingIndex by androidx.compose.runtime.mutableIntStateOf(-1)

    /** A press for PS2 Mode's screens; true when it was used. */
    fun handle(b: Ps2Button): Boolean {
        val c = controller
        // Nothing answers while the Browser or System Configuration goes back to the main menu, a
        // card is flown into, or System Configuration is coming up (the BIOS ignores presses then).
        if (c.leavingSince != 0L || cardOpening != 0L || Ps2Room.entering()) return true
        // A save's Information is read, not chosen from: Circle closes it.
        if (c.layout == Ps2Layout.INFO && c.dialog == null && b != Ps2Button.CIRCLE) return true
        val free = c.dialog == null && c.options == null && c.editing == null && c.progress == null
        // A video playing takes the pad its own way (its panel, seeking, the next video).
        if (c.layout == Ps2Layout.DVD && free) { Ps2Dvd.handle(c, b); return true }
        if ((c.layout == Ps2Layout.CD || c.layout == Ps2Layout.CD_PLAY) && free) when (b) {
            Ps2Button.TRIANGLE -> { Ps2Cd.showOptions(c); return true }
            Ps2Button.START -> { Ps2Cd.startButton(); return true }
            Ps2Button.L1 -> { Ps2Cd.step(-1); return true }
            Ps2Button.R1 -> { Ps2Cd.step(1); return true }
            Ps2Button.SQUARE -> return true
            else -> {}
        }
        if (c.layout == Ps2Layout.DVD_SETUP && free) when (b) {
            Ps2Button.L1, Ps2Button.LEFT -> { Ps2Dvd.setupPage(-1); return true }
            Ps2Button.R1, Ps2Button.RIGHT -> { Ps2Dvd.setupPage(1); return true }
            Ps2Button.SQUARE, Ps2Button.TRIANGLE, Ps2Button.START -> return true
            else -> {}
        }
        // The memory cards with the discs under them, as the console's Browser stands them.
        if (free && discPage() && b in setOf(Ps2Button.UP, Ps2Button.DOWN, Ps2Button.LEFT, Ps2Button.RIGHT)) {
            discMove(b)
            return true
        }
        val cols = when {
            !free -> 1
            c.layout == Ps2Layout.CD -> Ps2CdScene.columns(c.levels.lastOrNull()?.children?.size ?: 1)
            c.layout == Ps2Layout.CD_PLAY -> Ps2Cd.Button.entries.size
            c.layout == Ps2Layout.GRID && !browserSettingsShown() -> GRID_COLUMNS
            else -> 1
        }
        when (b) {
            Ps2Button.UP -> c.move(0, -1, cols)
            Ps2Button.DOWN -> c.move(0, 1, cols)
            Ps2Button.LEFT -> c.move(-1, 0, cols)
            Ps2Button.RIGHT -> c.move(1, 0, cols)
            Ps2Button.CROSS -> c.confirm()
            Ps2Button.CIRCLE -> c.back()
            Ps2Button.TRIANGLE -> c.openOptions()
            Ps2Button.SQUARE -> {
                showInfo = !showInfo
                Ps2Sounds.play(if (showInfo) Ps2Sounds.Sfx.PANEL_OPEN else Ps2Sounds.Sfx.PANEL_CLOSE)
            }
            // Start closes the in-game menu, back to the game.
            Ps2Button.START -> if (Ps2InGame.open.value) com.armsx2.ui.InGameOverlay.toggle()
            Ps2Button.L1 -> switchBrowserTab(browserTab - 1)
            Ps2Button.R1 -> switchBrowserTab(browserTab + 1)
        }
        return true
    }

    /**
     * The Browser's page: 0 the games, each by its memory card icon; 1 the memory cards in the
     * slots, as the console's Browser shows them; 2 the Browser's settings and the screens that
     * show what it shows (memory cards, saves, icons, texture packs). Each page keeps where its
     * cursor was.
     */
    var browserTab by androidx.compose.runtime.mutableIntStateOf(0)
    private val tabFocus = IntArray(BROWSER_TABS)

    /** The Browser's settings page's items, as the Browser last built them (routes look there too). */
    var browserSettingsNodes: List<Ps2Node> = emptyList()

    /** The Browser's settings page is up. */
    fun browserSettingsShown(): Boolean = browserTab == 2 && controller.levels.lastOrNull()?.node?.key == "browser"

    fun switchBrowserTab(tab: Int) {
        val c = controller
        val level = c.levels.lastOrNull() ?: return
        if (level.node.key != "browser" || c.busy || tab == browserTab || tab !in 0 until BROWSER_TABS) return
        tabFocus[browserTab] = level.focus
        browserTab = tab
        level.focus = tabFocus[tab]
        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
    }

    /** The Browser's memory card page with the discs on it: the cards in a row, the discs under them. */
    fun discPage(): Boolean {
        val level = controller.levels.lastOrNull() ?: return false
        return level.node.key == "browser" && browserTab == 1 && level.children.any { (it as? Ps2Node.Folder)?.art is Ps2Art.Disc }
    }

    /** Each item's row and column on the disc page: the cards along the top, the discs under them. */
    internal fun discCells(items: List<Ps2Node>): List<Pair<Int, Int>> {
        var card = 0; var disc = 0
        return items.map { n -> if ((n as? Ps2Node.Folder)?.art is Ps2Art.Disc) 1 to disc++ else 0 to card++ }
    }

    private fun discMove(b: Ps2Button) {
        val level = controller.levels.lastOrNull() ?: return
        val items = level.children
        val cells = discCells(items)
        val (r, col) = cells.getOrNull(level.focus) ?: return
        val dx = if (b == Ps2Button.LEFT) -1 else if (b == Ps2Button.RIGHT) 1 else 0
        val dy = if (b == Ps2Button.UP) -1 else if (b == Ps2Button.DOWN) 1 else 0
        Ps2Sounds.sideways = dx != 0
        val target = if (dx != 0) cells.indexOf(r to col + dx)
        else cells.withIndex().filter { it.value.first == r + dy }.minByOrNull { abs(it.value.second - col) }?.index ?: -1
        if (target >= 0) controller.setFocus(target)
    }

    /** How far each page ([Ps2Layout.TEXT]) is scrolled, by its list's key, in frame pixels. */
    val pageScroll = androidx.compose.runtime.mutableStateMapOf<String, Float>()

    /** A page scrolled on a step ([dy] down or up) past its items; the page keeps it in range. */
    fun pageStep(key: String, dy: Int) {
        pageScroll[key] = (pageScroll[key] ?: 0f) + dy * 64f
        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
    }

    /** Square in System Configuration: the focused setting's description in place of the list. */
    var showInfo by androidx.compose.runtime.mutableStateOf(false)

    const val GRID_COLUMNS = 5
    const val BROWSER_TABS = 3
}

/**
 * The 640x448 frame, letterboxed 4:3 in the space given, with [unit] screen pixels to a frame pixel;
 * everything PS2 Mode draws is placed in frame pixels so it keeps the console's proportions.
 */
@Composable
internal fun Ps2FrameBox(content: @Composable (unit: Float, frameW: Dp, frameH: Dp) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        val w = maxWidth; val h = maxHeight
        val fw = if (w / h > 4f / 3f) h * 4f / 3f else w
        val fh = fw * 3f / 4f
        val unit = with(LocalDensity.current) { fw.toPx() } / 640f
        // How far the screen goes past the console's 640 on each side, in frame pixels: the rooms
        // are drawn out to the edges, as the GL scene's frame widens to fill the screen.
        val margin = if (Ps2Aspect.fourThree) 0f else with(LocalDensity.current) { ((w - fw) / 2f).toPx() } / unit
        // And how far above and below its 448 rows (a frame row 480 / 448 as tall as a pixel is wide),
        // when Full Screen fills a screen taller than 4:3.
        val vmargin = if (!Ps2Aspect.full) 0f else with(LocalDensity.current) { ((h - fh) / 2f).toPx() } / (unit * 480f / 448f)
        // The console's 448 rows fill a 4:3 picture, so a frame pixel is 480/448 as tall as it is wide:
        // everything here is laid out in square frame pixels and stretched as the GL frame is.
        Box(Modifier.size(fw, fh)) {
            Box(Modifier.size(fw, fh).graphicsLayer { scaleY = 480f / 448f; transformOrigin = androidx.compose.ui.graphics.TransformOrigin(0.5f, 0f) }) {
                androidx.compose.runtime.CompositionLocalProvider(LocalPs2Margin provides margin.coerceAtLeast(0f), LocalPs2VMargin provides vmargin.coerceAtLeast(0f)) {
                    content(unit, fw, fh)
                }
            }
        }
    }
}

/** How far past the console's 640 frame pixels the screen reaches on each side, in frame pixels. */
internal val LocalPs2Margin = androidx.compose.runtime.compositionLocalOf { 0f }

/** How far past the console's 448 rows the screen reaches above and below, in frame rows (Full Screen on a tall screen). */
internal val LocalPs2VMargin = androidx.compose.runtime.compositionLocalOf { 0f }

/** Frame pixels as Dp, for placing composables (icons) in the frame. */
@Composable
internal fun Float.framePx(unit: Float): Dp = with(LocalDensity.current) { (this@framePx * unit).toDp() }

/** PS2 Mode's screens past the main menu, over the GL scene. */
@Composable
internal fun Ps2Overlay(home: com.armsx2.ui.home.HomeViewModel, settings: com.armsx2.ui.settingshub.SettingsViewModel) {
    val c = Ps2Ui.controller
    val browser = ps2BrowserNode(home, c, settings)
    val sysconf = ps2SysconfNode(settings, home)
    val version = ps2VersionNode()
    c.roots = listOf(browser, sysconf, version)
    // What the GL scene draws behind the lists: System Configuration's room for it and everything
    // opened inside it (any settings list), the main menu's orbs beside other rows and pages, nothing
    // under the Browser's own rooms. Set here, for all of them, so it never drops between screens.
    val top = c.levels.lastOrNull()?.node as? Ps2Node.Folder
    // The Browser's memory cards, and any other grid of them (Memory Cards under its Settings), stand
    // in the scene's 3D card room.
    val cardsGrid = top?.layout == Ps2Layout.GRID && top.key != "browser" &&
        c.levels.lastOrNull()?.children?.let { it.isNotEmpty() && it.all { n -> (n as? Ps2Node.Folder)?.art is Ps2Art.Card } } == true
    val cardsPage = ((top?.key == "browser" && Ps2Ui.browserTab == 1) || cardsGrid) && c.leavingSince == 0L
    val underBrowser = c.levels.firstOrNull()?.node?.key == "browser"
    val anyList = c.levels.any { (it.node as? Ps2Node.Folder)?.layout == Ps2Layout.LIST }
    // A list of rows or a page opened from the Browser (Texture Packs, the icon screens' pages) stands
    // in the Browser's room, as its grids do; a list of settings opened from it, in System Configuration's.
    val browserPage = underBrowser && !anyList
    val room = when {
        c.levels.isEmpty() -> Ps2Room.Kind.NONE
        // The update offer on launch comes before the boot: nothing drawn behind it, so the scene
        // holds (the boot plays once it is answered).
        top?.key == "update.offer" -> Ps2Room.Kind.NONE
        top?.layout == Ps2Layout.CD || top?.layout == Ps2Layout.CD_PLAY -> Ps2Room.Kind.CD
        top?.layout == Ps2Layout.DVD || top?.layout == Ps2Layout.DVD_SETUP -> Ps2Room.Kind.NONE
        cardsPage -> Ps2Room.Kind.CARDS
        top?.layout == Ps2Layout.GRID || top?.layout == Ps2Layout.DETAIL || top?.layout == Ps2Layout.INFO -> Ps2Room.Kind.NONE
        anyList -> Ps2Room.Kind.SYSCONF
        browserPage -> Ps2Room.Kind.NONE
        else -> Ps2Room.Kind.ORBS
    }
    // System Configuration on its way out to the main menu: the scene plays it, the list fades with it.
    val sysExiting = c.leavingSince != 0L && c.levels.singleOrNull()?.node?.key?.let { it in Ps2Controller.ROOM_ROOTS } == true
    androidx.compose.runtime.SideEffect {
        Ps2Room.underBrowser = underBrowser
        Ps2Room.kind = room
        Ps2Room.exiting = sysExiting
        if (!sysExiting) Ps2Room.exitDone = false
        if (room != Ps2Room.Kind.CARDS && Ps2Room.cardsDrawn.value) Ps2Room.cardsDrawn.value = false
        if (room != Ps2Room.Kind.CD && Ps2Room.cdDrawn.value) Ps2Room.cdDrawn.value = false
    }
    Ps2Layers {
        // The settings tab behind each open list, composed out of sight so its rows reach the list.
        for (level in c.levels) (level.node as? Ps2Node.Folder)?.host?.let { host -> androidx.compose.runtime.key(level.node.key) { Ps2HiddenHost { host() } } }
        val font = Ps2Assets.font.value
        val level = c.levels.lastOrNull()
        if (font != null && level != null) {
            val folder = level.node as? Ps2Node.Folder
            // A video plays across the whole screen, its panel in the frame over it.
            if (folder?.layout == Ps2Layout.DVD) Ps2DvdScreen(font)
            else Ps2FrameBox { unit, _, _ ->
                // A grid, and the same grid softened under a save's Information, are one composition:
                // the saves' icons carry on under the page and back out of it (made anew, each icon's
                // first frame was blank, and they flashed).
                val gridUnder = if (folder?.layout == Ps2Layout.INFO) ps2InfoGrid(c) else null
                val gridLevel = if (folder?.layout == Ps2Layout.GRID) level else gridUnder
                if (gridLevel != null) androidx.compose.runtime.key(gridLevel) {
                    Ps2GridSlot(font, unit, gridLevel, softened = gridUnder != null)
                }
                when (folder?.layout) {
                    Ps2Layout.CD, Ps2Layout.CD_PLAY -> Ps2CdView(font, unit)
                    Ps2Layout.DVD_SETUP -> Ps2DvdSetupView(font, unit, level)
                    Ps2Layout.GRID -> {}
                    Ps2Layout.DETAIL -> if (folder.art is Ps2Art.Save) Ps2SavePageView(font, unit, level, folder) else Ps2DetailView(font, unit, level, folder)
                    Ps2Layout.INFO -> Ps2InfoView(font, unit, level, folder)
                    Ps2Layout.VERSION -> Ps2VersionView(font, unit, level, folder)
                    Ps2Layout.ROWS -> Ps2RowsView(font, unit, level, folder, inBrowser = browserPage, ownRoom = browserPage)
                    Ps2Layout.TEXT -> Ps2TextView(font, unit, level, folder, inBrowser = browserPage)
                    else -> Ps2ListView(font, unit, level)
                }
            }
        }
    }
}

/**
 * PS2 Mode's layers over [content]: the options and the dialog, work under way, and notices; while
 * composed, the app's prompts and notes come here ([Ps2Ui.drawing]).
 */
@Composable
internal fun Ps2Layers(inGame: Boolean = false, content: @Composable () -> Unit) {
    androidx.compose.runtime.DisposableEffect(Unit) {
        Ps2Ui.drawing.intValue++
        onDispose { Ps2Ui.drawing.intValue-- }
    }
    // PS2 Mode's clock is made here, in the composition: its GL thread reads it too (the room's
    // clock, the orbs), and a state object first made there could not be read by a composition.
    remember { Ps2Clock.now() }
    // The top bars' clock ([ps2TopBar]) ticks while PS2 Mode's screens are up.
    LaunchedEffect(Unit) {
        while (true) {
            Ps2Now.millis.longValue = Ps2Clock.now()
            kotlinx.coroutines.delay(250)
        }
    }
    // The console's screens are laid out as the console lays them out, left to right in any
    // language: in Arabic or Persian a mirrored layout would carry their pictures and rows away
    // from the text the console draws at fixed places.
    androidx.compose.runtime.CompositionLocalProvider(
        androidx.compose.ui.platform.LocalLayoutDirection provides androidx.compose.ui.unit.LayoutDirection.Ltr,
    ) {
        // Report a problem and the prompts around it, in PS2 Mode's own screens.
        com.armsx2.ui.bugreport.Ps2ReportFlow(Ps2Ui.controller, inGame)
        Ps2BannerNotices()
        Ps2ShaderParams()
        if (!inGame) Ps2DriverOffer()
        content()
        Ps2Assets.font.value?.let { font ->
            Ps2DialogLayer(font)
            Ps2ProgressLayer(font)
            Ps2NoticeLayer(font)
        }
    }
}

// ---- hints ----

/** One button hint in the bottom bar: the BIOS's glyph and its word; tapping it presses the button. */
internal class Ps2Hint(val button: Ps2Button, val label: String)

/** The date and time in the top bar at the size the BIOS draws them (cells 32.5 rows of 40). */
internal const val BAR_SCALE = 0.8125f

/**
 * The console's hint row along the bottom bar. Each button keeps its own place, as the console puts
 * them (Square at the left, then Cross, Circle and Triangle); returns each hint's span for taps.
 */
internal fun DrawScope.ps2Hints(font: Ps2ComposeFont, hints: List<Ps2Hint>, unit: Float, y: Float = 394f, alpha: Float = 1f): List<Triple<Ps2Button, Float, Float>> {
    // The BIOS's sizes: each mark 25 x 24 at its slot, its word at three quarters size 28 to the right.
    val scale = 0.75f
    val spans = ArrayList<Triple<Ps2Button, Float, Float>>()
    for (h in hints) {
        val x = when (h.button) {
            Ps2Button.SQUARE -> 24f
            Ps2Button.CROSS -> 213f
            Ps2Button.CIRCLE -> 335f
            Ps2Button.TRIANGLE -> 499f
            else -> 24f
        }
        ps2Glyph(h.button, x, y + 6f, 25f, unit, alpha)
        ps2Text(font, h.label, x + 28f, y, unit, Ps2Colors.Text.copy(alpha = alpha), scale)
        spans += Triple(h.button, x, x + 28f + font.width(h.label, scale))
    }
    return spans
}

/** A face button's mark from the BIOS's own TEXCMARU, [size] wide and a pixel less tall, its top left at (x, y). */
internal fun DrawScope.ps2Glyph(b: Ps2Button, x: Float, y: Float, size: Float, unit: Float, alpha: Float = 1f) {
    val marks = Ps2Assets.buttons.value
    val cell = when (b) { Ps2Button.SQUARE -> 0 to 0; Ps2Button.TRIANGLE -> 1 to 0; Ps2Button.CROSS -> 0 to 1; Ps2Button.CIRCLE -> 1 to 1; else -> null }
    if (marks != null && cell != null) {
        drawImage(marks, srcOffset = IntOffset(cell.first * 32, cell.second * 32), srcSize = IntSize(32, 32),
            dstOffset = IntOffset((x * unit).roundToInt(), (y * unit).roundToInt()),
            dstSize = IntSize((size * unit).roundToInt(), ((size - 1f) * unit).roundToInt()), alpha = alpha)
        return
    }
    val cx = (x + size / 2f) * unit; val cy = (y + size / 2f) * unit
    val r = size / 2f * unit * 0.72f
    val stroke = androidx.compose.ui.graphics.drawscope.Stroke(width = size * unit * 0.14f)
    when (b) {
        Ps2Button.CROSS -> {
            val col = Color(0xFF8C9CFF)
            drawLine(col, Offset(cx - r, cy - r), Offset(cx + r, cy + r), strokeWidth = size * unit * 0.16f)
            drawLine(col, Offset(cx + r, cy - r), Offset(cx - r, cy + r), strokeWidth = size * unit * 0.16f)
        }
        Ps2Button.CIRCLE -> drawCircle(Color(0xFFFF6A6A), r, Offset(cx, cy), style = stroke)
        Ps2Button.TRIANGLE -> {
            val p = Path().apply { moveTo(cx, cy - r); lineTo(cx + r, cy + r * 0.8f); lineTo(cx - r, cy + r * 0.8f); close() }
            drawPath(p, Color(0xFF3CDC8C), style = stroke)
        }
        Ps2Button.SQUARE -> drawRect(Color(0xFFFF8CD0), Offset(cx - r * 0.85f, cy - r * 0.85f), Size(r * 1.7f, r * 1.7f), style = stroke)
        else -> {}
    }
}

/** The hint under a tap at frame x, or null. */
internal fun ps2HintAt(spans: List<Triple<Ps2Button, Float, Float>>, x: Float): Ps2Button? =
    spans.firstOrNull { x in (it.second - 10f)..(it.third + 10f) }?.first

// ---- the Browser ----

/**
 * The Browser's room as the BIOS draws it: one Gouraud quad over the frame, (172, 172, 172) at the
 * top left, (82, 82, 72) top right, (122, 122, 122) bottom left and (42, 42, 32) bottom right, as two
 * triangles; TEXBICHI's checker added eight times over it lifts it about four levels. Then the bars.
 * [colour], the Browser Color setting's ([rememberPs2RoomColor]), lights it in that colour instead of
 * white, its shading kept.
 */
internal fun DrawScope.browserRoom(unit: Float, tint: Color? = null, margin: Float = 0f, colour: Color? = null, vmargin: Float = 0f) {
    if (Ps2InGame.bareNow) return
    // The room's quad runs on past the frame's edges as its shading would, out to the screen's: to
    // the sides, and in Full Screen above and below the 448 rows ([vmargin]).
    val m = margin * unit
    val vm = vmargin * unit
    drawRect(Color.Black, topLeft = Offset(-m, -vm), size = Size(640f * unit + 2f * m, 448f * unit + 2f * vm))
    fun shade(x: Float, l: Int, r: Int) = (l + (r - l) * x).toInt().coerceIn(0, 251)
    val x0 = -margin / 640f; val x1 = 1f + margin / 640f
    fun level(x: Float, top: Boolean, blue: Boolean): Float =
        if (blue) (if (top) shade(x, 172, 72) else shade(x, 122, 32)).toFloat()
        else (if (top) shade(x, 172, 82) else shade(x, 122, 42)).toFloat()
    // A row's level, run on above and below the 448 rows as it runs down them (t = row / 448).
    fun c(x: Float, t: Float): Int {
        fun at(blue: Boolean) = (level(x, true, blue) + (level(x, false, blue) - level(x, true, blue)) * t).toInt().coerceIn(0, 251)
        val v = at(false); val b = at(true)
        if (colour == null) return android.graphics.Color.rgb(v + 4, v + 4, b + 4)
        fun lit(level: Int, k: Float) = ((level + 4) * k).toInt().coerceIn(0, 255)
        return android.graphics.Color.rgb(lit(v, colour.red), lit(v, colour.green), lit(b, colour.blue))
    }
    val w = 640f * unit; val h = 448f * unit
    val l = -m; val r = w + m
    val t0 = -vmargin / 448f; val t1 = 1f + vmargin / 448f
    val y0 = -vm; val y1 = h + vm
    val pos = floatArrayOf(l, y0, r, y0, l, y1, r, y0, l, y1, r, y1)
    val col = intArrayOf(c(x0, t0), c(x1, t0), c(x0, t1), c(x1, t0), c(x0, t1), c(x1, t1))
    drawIntoCanvas { cv -> cv.nativeCanvas.drawGouraud(pos, col) }
    // The BIOS's black strips under the top bar and the hints, but in Full Screen, where the room
    // runs on under them (and a detail's shade with it).
    if (Ps2Aspect.full) {
        tint?.let { drawRect(it, topLeft = Offset(l, y0), size = Size(r - l, y1 - y0)) }
        return
    }
    drawRect(Color.Black, topLeft = Offset(l, 0f), size = Size(r - l, 56f * unit))
    drawRect(Color.Black, topLeft = Offset(l, 392f * unit), size = Size(r - l, h - 392f * unit))
    tint?.let { drawRect(it, topLeft = Offset(l, 56f * unit), size = Size(r - l, 336f * unit)) }
}

/**
 * Gouraud triangles: [pos] holds each vertex's x and y, [col] its colour. The paint is white, never
 * the default black: the first Android 13 releases blend the paint's colour into the vertices'
 * when there is no shader, and a black paint draws every triangle black there.
 */
internal fun android.graphics.Canvas.drawGouraud(pos: FloatArray, col: IntArray) =
    drawVertices(android.graphics.Canvas.VertexMode.TRIANGLES, pos.size, pos, 0, null, 0, col, 0, null, 0, 0, GOURAUD_PAINT)

private val GOURAUD_PAINT = android.graphics.Paint().apply { color = android.graphics.Color.WHITE }

/**
 * How a grid's rows run: the console's four rows of icons 64 apart, whose icons stand on their row
 * and reach up into the one above; or three rows 100 apart for what fills its whole cell (covers,
 * memory cards), so nothing reaches into the next row.
 */
private class GridShape(val rows: Int, val pitch: Float, val first: Float)
private val ICON_ROWS = GridShape(4, 64f, 132f)
private val TALL_ROWS = GridShape(3, 100f, 142f)

/** The shape for [items]: tall rows when they are memory cards, or games shown by their covers. */
private fun gridShape(items: List<Ps2Node>): GridShape {
    val tall = items.any { n ->
        (n is Ps2Node.Game && Ps2BrowserArt.mode.intValue != Ps2BrowserArt.ICONS) || (n as? Ps2Node.Folder)?.art is Ps2Art.Card
    }
    return if (tall) TALL_ROWS else ICON_ROWS
}

/**
 * Where cell [i] of [count] sits (its centre), for the row [top] scrolled to the top. A few items
 * stand in one row across the middle, larger, as the Browser shows its memory cards; more fill the
 * rows of icons the console shows a memory card's saves in ([shape]).
 */
private fun cellCentre(i: Int, top: Int, count: Int, shape: GridShape): Offset {
    if (count <= Ps2Ui.GRID_COLUMNS) return Offset(320f + (i - (count - 1) / 2f) * CARD_PITCH, 240f)
    val col = i % Ps2Ui.GRID_COLUMNS
    val row = i / Ps2Ui.GRID_COLUMNS - top
    return Offset(320f + (col - 2) * 86f, shape.first + row * shape.pitch)
}

/**
 * The memory card page with the discs, as the console's Browser stands a disc in the drive under the
 * cards: the cards 120 apart at the BIOS's 0.77 of their one-row size, the discs under them.
 */
private const val DISC_PAGE_CARD = 0.77f

private fun discCentre(cell: Pair<Int, Int>): Offset =
    if (cell.first == 0) Offset(260.5f + cell.second * 120f, 197f) else Offset(256f + cell.second * 120f, 281f)

/** Which item a tap on the disc page is on. */
private fun discHit(x: Float, y: Float, cells: List<Pair<Int, Int>>): Int? =
    cells.indices.minByOrNull { val p = discCentre(cells[it]); abs(p.x - x) + abs(p.y - y) }?.takeIf {
        val p = discCentre(cells[it]); abs(p.x - x) < 56f && abs(p.y - y) < 44f
    }

/** How large a cell is drawn: the one-row layout's are larger. */
private fun cellScale(count: Int) = if (count <= Ps2Ui.GRID_COLUMNS) 1.35f else 1f

/** The BIOS's memory cards stand 156 frame pixels apart (centres at 242 and 398 for two). */
private const val CARD_PITCH = 156f

@Composable
internal fun Ps2GridView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder, backdrop: Boolean = false) {
    val c = Ps2Ui.controller
    // Under a dialog the icons, the cards' slots and the orb fade out ([ps2Veil]); the scene's cards
    // go under the room's haze.
    val veil = ps2Veil()
    androidx.compose.runtime.DisposableEffect(Unit) { onDispose { Ps2Room.veil = 0f } }
    MemcardCovers.generation.intValue
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val shape = gridShape(items)
    // The rows scroll so the focused one stays in sight.
    val row = focus / Ps2Ui.GRID_COLUMNS
    val top = remember(folder.key) { intArrayOf(0) }
    if (row < top[0]) top[0] = row
    if (row >= top[0] + shape.rows) top[0] = row - shape.rows + 1
    val first = top[0] * Ps2Ui.GRID_COLUMNS
    val shown = items.subList(min(first, items.size), min(first + shape.rows * Ps2Ui.GRID_COLUMNS, items.size))
    val focused = items.getOrNull(focus)
    val card = folder.art as? Ps2Art.Card
    // The card's free space under its name, as the console shows it; read again after a copy or delete.
    val freeKb by androidx.compose.runtime.produceState<Long?>(null, card?.file, Ps2Saves.changes.intValue) {
        value = card?.file?.let { f -> kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { com.armsx2.memcard.Ps2MemoryCard.freeKb(f) } }
    }
    // A card with no file system says so under its name, and is asked about ([Ps2CardTask], Format).
    val formatted by androidx.compose.runtime.produceState<Boolean?>(null, card?.file, Ps2Saves.changes.intValue) {
        value = card?.file?.let { f -> kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { Ps2Saves.formatted(f) } }
    }
    val formatTask = c.cardTask?.takeIf { it.kind == Ps2CardTask.Kind.FORMAT && it.pageKey == folder.key }
    var taskNow by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(formatTask) { if (formatTask != null) while (true) withFrameMillis { taskNow = System.nanoTime() } }
    val hints = buildList {
        if (focused != null) add(Ps2Hint(Ps2Button.CROSS, str("ps2.enter")))
        add(Ps2Hint(Ps2Button.CIRCLE, str("action.back")))
        if (ps2HasOptions(focused)) add(Ps2Hint(Ps2Button.TRIANGLE, ps2OptionsLabel(focused)))
    }
    var spans by remember { androidx.compose.runtime.mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val isRoot = folder.key == "browser"
    val tabNames = listOf(str("games.section.allGames"), str("ps2.browser.cardsMedia"), str("action.settings"))
    // The Browser's settings page: its rows in place of the icons, under the same page names.
    val settingsPage = isRoot && Ps2Ui.browserTab == 2
    // A memory card flown into or back out of, in BIOS frames ([Ps2CardFlight]): the Browser's, or
    // any other list of cards (System Configuration's Memory Cards).
    val flightGrid = isRoot || items.any { (it as? Ps2Node.Folder)?.art is Ps2Art.Card }
    val opening = if (flightGrid) Ps2Ui.cardOpening else 0L
    val closing = if (flightGrid) Ps2Ui.cardClosing else 0L
    var flightNow by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(opening, closing) {
        if (opening == 0L && closing == 0L) return@LaunchedEffect
        while (true) {
            withFrameMillis { flightNow = System.nanoTime() }
            if (opening != 0L && Ps2Room.flightFrames(opening, flightNow) >= Ps2CardFlight.IN) {
                val node = Ps2Ui.cardOpeningNode
                Ps2Ui.cardOpening = 0L
                Ps2Ui.cardOpeningNode = null
                Ps2Ui.cardEntry = System.nanoTime()
                node?.let { c.open(it, silent = true) }
                break
            }
            if (closing != 0L && Ps2Room.flightFrames(closing, flightNow) >= Ps2CardFlight.BACK) { Ps2Ui.cardClosing = 0L; break }
        }
    }
    val inF = if (opening != 0L) Ps2Room.flightFrames(opening, max(flightNow, opening)) else -1f
    val backF = if (closing != 0L) Ps2Room.flightFrames(closing, max(flightNow, closing)) else -1f
    // A card's saves come up after the flight in: its mark grows at the top left, its name and saves after.
    val entryF = if (card != null && Ps2Ui.cardEntry != 0L) (System.nanoTime() - Ps2Ui.cardEntry) / 1e9f * 59.94f else Float.MAX_VALUE
    if (card != null && entryF < Ps2CardFlight.SHOWN) {
        var tick by remember { mutableLongStateOf(0L) }
        LaunchedEffect(Ps2Ui.cardEntry) { while ((System.nanoTime() - Ps2Ui.cardEntry) / 1e9f * 59.94f < Ps2CardFlight.SHOWN) withFrameMillis { tick = it } }
        @Suppress("UNUSED_EXPRESSION") tick
    }
    val chrome = when {
        inF >= 0f -> Ps2CardFlight.chromeIn(inF)
        backF >= 0f -> Ps2CardFlight.chromeBack(backF)
        card != null -> ((entryF - 18f) / 12f).coerceIn(0f, 1f)
        else -> 1f
    }
    val hintAlpha = when {
        inF >= 0f -> Ps2CardFlight.chromeIn(inF)
        // Back, the BIOS shows its hints once the card has settled.
        backF >= 0f -> ((backF - (Ps2CardFlight.BACK - 2f)) / 2f).coerceIn(0f, 1f)
        card != null -> ((entryF - 6f) / 3f).coerceIn(0f, 1f)
        else -> 1f
    }
    var tabSpans by remember { androidx.compose.runtime.mutableStateOf<List<Pair<Float, Float>>>(emptyList()) }
    // The touch handlers are set up once per list and outlive this composition: they read the cells
    // as they are now through this (the Browser's pages share one list, and the games come in late).
    val cells = androidx.compose.runtime.rememberUpdatedState(items.size to shape)
    // The memory card page with the discs: the cards in a row, the discs under them, as the console's.
    val discPage = isRoot && Ps2Ui.browserTab == 1 && items.any { (it as? Ps2Node.Folder)?.art is Ps2Art.Disc }
    val discCells = if (discPage) Ps2Ui.discCells(items) else emptyList()
    val discNow = androidx.compose.runtime.rememberUpdatedState(discCells)
    fun at(i: Int): Offset = if (discPage) discCentre(discCells[i]) else cellCentre(i, top[0], items.size, shape)
    Box(
        // Under a save's Information it is only the room and its saves, taking no touches.
        if (backdrop) Modifier.fillMaxSize() else Modifier.fillMaxSize()
            .pointerInput(folder.key, unit) {
                detectTapGestures(
                    onTap = { p ->
                        val fx = p.x / unit; val fy = p.y / unit
                        if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                        // Format now?: a tap on Yes or No chooses it, as on a save's page. Nothing else
                        // on the page takes a touch while it asks.
                        val format = c.cardTask?.takeIf { it.kind == Ps2CardTask.Kind.FORMAT && it.pageKey == folder.key }
                        if (format != null) {
                            val reach = FORMAT_CHOICE_DX + 68f
                            if (format.step == Ps2CardTask.Step.ASK && fy in FORMAT_YES_NO_TOP - 8f..FORMAT_YES_NO_TOP + 34f && fx in 320f - reach..320f + reach) {
                                val wantYes = fx < 320f
                                if (format.yes != wantYes) c.move(if (wantYes) -1 else 1, 0)
                                c.confirm()
                            }
                            return@detectTapGestures
                        }
                        // The page names along the top: a tap there turns to that page.
                        if (isRoot && fy < 84f) {
                            tabSpans.indexOfFirst { fx in (it.first - 8f)..(it.second + 8f) }.takeIf { it >= 0 }?.let { Ps2Ui.switchBrowserTab(it) }
                            return@detectTapGestures
                        }
                        val hit = (if (discNow.value.isNotEmpty()) discHit(fx, fy, discNow.value) else gridHit(fx, fy, top[0], cells.value.first, cells.value.second)) ?: return@detectTapGestures
                        if (hit == c.levels.lastOrNull()?.focus) c.confirm() else c.setFocus(hit)
                    },
                    onLongPress = { p ->
                        val hit = (if (discNow.value.isNotEmpty()) discHit(p.x / unit, p.y / unit, discNow.value) else gridHit(p.x / unit, p.y / unit, top[0], cells.value.first, cells.value.second)) ?: return@detectTapGestures
                        c.setFocus(hit)
                        c.openOptions()
                    },
                )
            }
            .pointerInput(folder.key, unit) {
                var dragged = 0f
                detectDragGestures(onDragStart = { dragged = 0f }) { _, d ->
                    dragged += d.y / unit
                    while (dragged <= -56f) { c.move(0, 1, Ps2Ui.GRID_COLUMNS); dragged += 56f }
                    while (dragged >= 56f) { c.move(0, -1, Ps2Ui.GRID_COLUMNS); dragged -= 56f }
                }
            },
    ) {
        val margin = LocalPs2Margin.current
        val vmargin = LocalPs2VMargin.current
        val roomColour by rememberPs2RoomColor(ps2ArtOf(focused))
        // The Browser's memory cards are the scene's to draw (in 3D, as the BIOS draws them, and
        // their flights): it is told where they stand and what is flying, and once it has drawn them
        // the room and the cards here stand aside; the names, hints and orb stay.
        // Any other grid of memory cards (Memory Cards under Settings) too: its shown cards, in their
        // rows, smaller when there are more than one row holds.
        val cardsByScene = (!isRoot || Ps2Ui.browserTab == 1) && items.any { (it as? Ps2Node.Folder)?.art is Ps2Art.Card } &&
            items.all { (it as? Ps2Node.Folder)?.art is Ps2Art.Card || (discPage && (it as? Ps2Node.Folder)?.art is Ps2Art.Disc) }
        androidx.compose.runtime.SideEffect { Ps2Room.veil = if (cardsByScene) veil else 0f }
        if (cardsByScene) androidx.compose.runtime.SideEffect {
            // The scene draws the cards; on the disc page they come first, the discs (drawn here) after.
            val n = if (discPage) discCells.count { it.first == 0 } else shown.size
            Ps2Room.cardXs = FloatArray(n) { at(first + it).x }
            Ps2Room.cardYs = FloatArray(n) { at(first + it).y }
            Ps2Room.cardSize = if (discPage) DISC_PAGE_CARD else if (items.size <= Ps2Ui.GRID_COLUMNS) 1f else 150f / 186f
            Ps2Room.cardChosen = (if (Ps2Ui.cardOpening != 0L) Ps2Ui.cardOpeningIndex else Ps2Ui.cardClosingIndex) - first
            Ps2Room.cardOpenAt = Ps2Ui.cardOpening
            Ps2Room.cardCloseAt = Ps2Ui.cardClosing
        }
        // Not while the Browser leaves: the scene's room has gone dark by then, and the cards and the
        // room here fade out as on its other pages (the scene's last card frame could leave the flag set).
        val sceneHasCards = cardsByScene && Ps2Room.cardsDrawn.value && c.leavingSince == 0L
        Canvas(Modifier.fillMaxSize()) {
            // The cards' room is the scene's, lit in this colour: handed over as it is drawn, so a
            // colour that moves (Color Cycle) moves there too without this list composing again.
            if (cardsByScene) Ps2Room.roomColour = roomColour?.let { (it.toArgb() and 0xFFFFFF) or 0x01000000 } ?: 0
            if (!sceneHasCards) browserRoom(unit, margin = margin, colour = roomColour, vmargin = vmargin)
            if (backdrop) return@Canvas
            ps2TopBar(font, unit)
            // Where the focused item's name may start: after the page names when they are there.
            var titleLeft = 316f
            // In the in-game menu its START Resume button holds the top left: the list's name comes after it.
            val nameShift = if (Ps2InGame.open.value) ps2ResumeButtonRight(font) + 12f - 24f else 0f
            if (card != null) {
                // The card's mark grows from a point at the top left as the BIOS brings it, then its name.
                val mark = ((entryF - 6f) / 15f).coerceIn(0f, 1f)
                if (mark > 0f) drawCardGlyph(nameShift + 22f + 9f * (1f - mark), 64f + 7.7f * (1f - mark), 18f * mark, unit)
                ps2Text(font, ps2CardName(card.slot), nameShift + 46f, 54f, unit, Ps2Colors.Text.copy(alpha = chrome), 0.6f)
                val under = when {
                    // Unformatted until its Format is over, as the BIOS's header says (the change itself is quicker).
                    formatted == false || (formatTask != null && formatTask.step != Ps2CardTask.Step.DONE) -> I18n.get("ps2.unformattedShort")
                    freeKb != null -> I18n.get("ps2.freeSpace").format(String.format(java.util.Locale.US, "%,d", freeKb))
                    else -> "${items.size} ${I18n.get("ps2.saves")}"
                }
                ps2Text(font, under, nameShift + 46f, 72f, unit, Ps2Colors.Dim.copy(alpha = chrome), 0.45f)
            } else if (isRoot && chrome < 1f) {
                // Flying into a card or back: the page names and the card's name are not there.
                focused?.takeIf { it !is Ps2Node.Line && chrome > 0f }?.let { titleTopRightAlpha(font, it.title, unit, chrome) }
            } else if (isRoot) {
                // The Browser's two pages along the top left, the open one lit, with L1 and R1 to turn.
                var x = 24f
                val spansNow = ArrayList<Pair<Float, Float>>()
                drawShoulder("L1", x, 58f, unit, font)
                x += 30f
                for ((k, name) in tabNames.withIndex()) {
                    val w = font.width(name, 0.6f)
                    ps2Text(font, name, x, 54f, unit, if (k == Ps2Ui.browserTab) Ps2Colors.Text else Ps2Colors.Unselected, 0.6f)
                    spansNow += x to x + w
                    x += w + 18f
                }
                drawShoulder("R1", x - 6f, 58f, unit, font)
                tabSpans = spansNow
                titleLeft = x - 6f + 24f + 14f
            } else {
                // Any other grid (System Configuration's Memory Cards, Load / Manage Saves, the icon
                // screens) by its own name, where the Browser names its page.
                ps2Text(font, folder.title, nameShift + 24f, 54f, unit, Ps2Colors.Text, fitScale(font, folder.title, 0.6f, (titleLeft - 12f - nameShift - 24f).coerceAtMost(280f)))
            }
            if (settingsPage) return@Canvas
            if (!(isRoot && chrome < 1f)) focused?.takeIf { it !is Ps2Node.Line }?.let { titleTopRightAlpha(font, it.title, unit, chrome, titleLeft) }

            // A list that is only a note (loading, nothing found) shows it where the icons would be.
            (items.singleOrNull() as? Ps2Node.Line)?.let { note ->
                for ((k, line) in wrap(font, note.title, 460f, 0.7f).take(4).withIndex()) {
                    ps2TextCentred(font, line, 320f, 196f + k * 24f, unit, Ps2Colors.Text.copy(alpha = 1f - veil), 0.7f)
                }
            }
            if (formatTask != null) {
                // Format now? and how it goes, in the card's page, as the BIOS asks.
                formatLines(font, formatTask, unit, taskNow, Ps2Assets.orbGlow.value)
            } else if (items.isEmpty() && !(card != null && formatted != true)) {
                // An empty card says so in the BIOS's words; one not yet read, or not formatted, says nothing.
                val empty = when {
                    card != null -> "ps2.noData"
                    isRoot && Ps2Ui.browserTab == 1 -> "memcard.empty"
                    else -> "ps2.noGames"
                }
                ps2TextCentred(font, I18n.get(empty), 320f, if (card != null) 212f else 205f, unit, Ps2Colors.Text.copy(alpha = 1f - veil), 0.8f)
            }
            // What the list's player plays, under its items.
            folder.footnote?.let { note ->
                for ((k, line) in wrap(font, note, 580f, 0.42f).take(2).withIndex()) ps2TextCentred(font, line, 320f, 362f + k * 15f, unit, Ps2Colors.Dim, 0.42f)
            }
            spans = ps2Hints(font, formatTask?.hints(taskNow) ?: hints, unit, alpha = hintAlpha)
        }
        if (settingsPage) {
            Ps2RowsView(font, unit, level, folder, inBrowser = true) { fx ->
                tabSpans.indexOfFirst { fx in (it.first - 8f)..(it.second + 8f) }.takeIf { it >= 0 }?.let { Ps2Ui.switchBrowserTab(it) }
            }
        }
        // Over the scene's cards, which slots each is in, going and coming with the names in a flight.
        val marksAlpha = min(chrome, hintAlpha) * (1f - veil)
        if (sceneHasCards && !isRoot && marksAlpha > 0f) Box(Modifier.fillMaxSize().graphicsLayer { alpha = marksAlpha }) {
            for ((j, node) in shown.withIndex()) {
                val art = (node as? Ps2Node.Folder)?.art as? Ps2Art.Card ?: continue
                if (art.slots.isEmpty()) continue
                val p = at(first + j)
                Ps2CardSlots(art.slots, p.x, p.y + 40f, unit)
            }
        }
        // The saves fade in after the flight into their card.
        val cellsAlpha = if (card != null) ((entryF - 6f) / 18f).coerceIn(0f, 1f) else 1f
        if (!settingsPage) Box(Modifier.fillMaxSize().graphicsLayer { alpha = 1f - veil }) { for ((j, node) in shown.withIndex()) {
            // The scene draws the cards once it has them; the discs beside them are drawn here. The
            // cards stay composed here unseen meanwhile, ready the moment the scene hands them back as
            // the Browser leaves: composed only then, their icons came in a second late.
            val hidden = sceneHasCards && (node as? Ps2Node.Folder)?.art !is Ps2Art.Disc
            val index = first + j
            val p = at(index)
            val flight = when {
                inF >= 0f -> Ps2CardFlight.cardIn(inF, index == Ps2Ui.cardOpeningIndex)
                backF >= 0f -> Ps2CardFlight.cardBack(backF, index == Ps2Ui.cardClosingIndex)
                else -> null
            }
            Box(
                Modifier.fillMaxSize().graphicsLayer {
                    if (hidden) {
                        alpha = 0f
                    } else if (flight != null) {
                        // About the cell's own centre, as the camera flies at it.
                        transformOrigin = androidx.compose.ui.graphics.TransformOrigin(p.x / 640f, p.y / 480f)
                        cameraDistance = 8f * density
                        rotationX = flight[0]
                        scaleX = flight[1]; scaleY = flight[1]
                        translationX = flight[2] * unit; translationY = flight[3] * unit
                        alpha = flight[4]
                    } else if (cellsAlpha < 1f) alpha = cellsAlpha
                },
            ) {
                Ps2Cell(node, focused = index == focus, x = p.x, y = p.y, unit = unit, scale = if (discPage) DISC_PAGE_CARD else cellScale(items.size), tall = shape === TALL_ROWS)
            }
        } }
        // The way in from the main menu and the way back out, in BIOS frames: in, the Browser
        // comes up from black over 89 frames; out, its light slides off to the right turning the
        // menu's blue while the room goes dark over 90, and the menu comes back at 98.
        val entry = if (isRoot) Ps2Ui.browserEntry else 0L
        val leaving = if (isRoot) c.leavingSince else 0L
        var now by remember { mutableLongStateOf(System.nanoTime()) }
        LaunchedEffect(entry, leaving) {
            while (true) {
                withFrameMillis { now = System.nanoTime() }
                val inDone = entry == 0L || (now - entry) / 1e9f * 59.94f > BROWSER_IN
                if (leaving != 0L && (now - leaving) / 1e9f * 59.94f >= BROWSER_OUT) { c.finishLeaving(); break }
                if (inDone && leaving == 0L) break
            }
        }
        val inFrames = if (entry != 0L) (now - entry).coerceAtLeast(0L) / 1e9f * 59.94f else Float.MAX_VALUE
        val outFrames = if (leaving != 0L) (now - leaving).coerceAtLeast(0L) / 1e9f * 59.94f else -1f
        // The Browser's orb over the focused item, as the BIOS lays its light on the chosen card.
        if (!settingsPage && focused != null && focus - first in shown.indices && backF < 0f && (inF < 0f || inF < 8f)) {
            val p = at(focus)
            Box(Modifier.fillMaxSize().graphicsLayer { alpha = (if (inF >= 0f) (1f - inF / 8f).coerceIn(0f, 1f) else 1f) * (1f - veil) }) {
                Ps2BrowserOrb(p.x, p.y, unit, outFrames)
            }
        }
        val dark = max((1f - inFrames / BROWSER_IN).coerceIn(0f, 1f), ((outFrames - 8f) / (BROWSER_OUT - 8f)).coerceIn(0f, 1f))
        if (dark > 0f) Canvas(Modifier.fillMaxSize()) { ps2Dark(dark) }
    }
}

/**
 * Flying into a memory card from the Browser's cards and back out, as the BIOS's camera does, in BIOS
 * frames (from its recording): in, the chosen card tilts flat toward the viewer, past edge-on, grows
 * and sweeps up past the eye in 22 frames while the other cards drift off to the right, the orb and the
 * names going; the card's saves then come up. Back, the room shows alone for 12 frames, then the card
 * flies back down into its place over 24, and the orb comes up on it after.
 */
internal object Ps2CardFlight {
    const val IN = 22f
    const val BACK = Ps2CardStage.BACK
    /** Frames after the flight in until the card's page is fully up. */
    const val SHOWN = 30f

    private fun table(x: Float, xs: FloatArray, ys: FloatArray): Float {
        if (x <= xs[0]) return ys[0]
        for (i in 1 until xs.size) if (x <= xs[i]) {
            val t = (x - xs[i - 1]) / (xs[i] - xs[i - 1])
            return ys[i - 1] + (ys[i] - ys[i - 1]) * t
        }
        return ys.last()
    }

    private val P = floatArrayOf(0f, 0.07f, 0.2f, 0.34f, 0.48f, 0.61f, 0.75f, 0.88f, 1f)
    private val TILT = floatArrayOf(0f, 0f, 25f, 60f, 88f, 100f, 106f, 110f, 112f)
    private val GROW = floatArrayOf(1f, 1f, 1.08f, 1.3f, 1.9f, 3f, 6f, 12f, 30f)
    private val RISE = floatArrayOf(0f, 0f, 0f, 0f, 0f, -20f, -90f, -160f, -240f)
    private val OTHER_GROW = floatArrayOf(1f, 1f, 1.02f, 1.05f, 1.25f, 1.45f, 1.6f, 1.65f, 1.7f)
    private val OTHER_X = floatArrayOf(0f, 0f, 5f, 15f, 40f, 120f, 190f, 230f, 260f)
    private val OTHER_Y = floatArrayOf(0f, 0f, 2f, 6f, 15f, 24f, 30f, 36f, 40f)

    /** {tilt, scale, dx, dy, alpha} for a card at stage [p] (0 in its place, 1 past the eye). */
    private fun at(p: Float, chosen: Boolean): FloatArray =
        if (chosen) floatArrayOf(table(p, P, TILT), table(p, P, GROW), 0f, table(p, P, RISE), if (p > 0.9f) ((1f - p) / 0.1f).coerceIn(0f, 1f) else 1f)
        else floatArrayOf(0f, table(p, P, OTHER_GROW), table(p, P, OTHER_X), table(p, P, OTHER_Y), 1f)

    fun cardIn(f: Float, chosen: Boolean) = at((f / IN).coerceIn(0f, 1f), chosen)

    /** Back out: the room alone while the saves go, then the chosen card flies back; the others are in place. */
    fun cardBack(f: Float, chosen: Boolean): FloatArray {
        val wait = Ps2CardStage.BACK_WAIT
        return if (f < wait) floatArrayOf(0f, 1f, 0f, 0f, 0f)
        else if (!chosen) floatArrayOf(0f, 1f, 0f, 0f, 1f)
        else at((1f - (f - wait) / Ps2CardStage.BACK_FLY).coerceIn(0f, 1f), true)
    }

    /**
     * The names and hints: going over frames 6-12 of the flight in; back, the names as the card comes
     * into sight (the BIOS's at its frame 27), the hints as it settles.
     */
    fun chromeIn(f: Float) = (1f - (f - 6f) / 6f).coerceIn(0f, 1f)
    fun chromeBack(f: Float) = ((f - (Ps2CardStage.BACK_WAIT - 1f)) / 6f).coerceIn(0f, 1f)
}

/**
 * How far a dialog has cleared the screen under it (0 to 1). The screen's own items, icons and names
 * fade out under a dialog ([ps2Faded]) while its room, top bar and hints stay, so the dialog's words
 * and buttons never sit on the screen's own (a card's labels under the dialog's Slot 1 and Slot 2, a
 * page's chosen Delete beside the dialog's).
 */
@Composable
internal fun ps2Veil(): Float {
    val veil by animateFloatAsState(if (Ps2Ui.controller.dialog != null) 1f else 0f, tween(170), label = "veil")
    return veil
}

/** [block] drawn at [alpha] as one layer: a screen's own items under a dialog ([ps2Veil]). */
internal inline fun DrawScope.ps2Faded(alpha: Float, block: DrawScope.() -> Unit) {
    if (alpha <= 0.001f) return
    if (alpha >= 0.999f) { block(); return }
    val canvas = drawContext.canvas
    canvas.saveLayer(androidx.compose.ui.geometry.Rect(Offset.Zero, size), androidx.compose.ui.graphics.Paint().also { it.alpha = alpha })
    block()
    canvas.restore()
}

/** The room a detail stands in, on its own: [art]'s icon colours, else the Browser's dimmed room. */
@Composable
internal fun Ps2RoomBackdrop(art: Ps2Art?, unit: Float) {
    val margin = LocalPs2Margin.current
    val vmargin = LocalPs2VMargin.current
    val backdrop = if (ps2IconBackdrops()) rememberPs2Backdrop(art) else null
    val lit by animateFloatAsState(if (backdrop != null) 1f else 0f, tween(400), label = "roomBackdrop")
    val colour by rememberPs2RoomColor(art)
    Canvas(Modifier.fillMaxSize()) {
        browserRoom(unit, tint = detailShade(colour), margin = margin, colour = colour, vmargin = vmargin)
        if (backdrop != null && lit > 0f) ps2Backdrop(backdrop, unit, margin, lit, vmargin)
    }
}

/**
 * Whether a detail stands on its icon's own colours: with the Browser's default colour, as the
 * console shows a save; with a colour of the player's (Dynamic, Color Cycle, their own), on the room
 * in that colour, as the Browser's other pages are.
 */
internal fun ps2IconBackdrops(): Boolean = Ps2BrowserColor.mode.intValue == Ps2BrowserColor.DEFAULT

/**
 * How a room is dimmed behind a detail: the console's deep blue over its grey room, or plain dark
 * over a room lit in a colour of the player's, so the colour stays its own.
 */
internal fun detailShade(colour: Color?): Color =
    if (colour == null) Color(0xFF14146E).copy(alpha = 0.72f) else Color.Black.copy(alpha = 0.55f)

/** The art an item shows (a game's icon, a save's), for the room's Dynamic colour. */
internal fun ps2ArtOf(node: Ps2Node?): Ps2Art? = when (node) {
    is Ps2Node.Game -> Ps2Art.Game(node.game)
    is Ps2Node.Folder -> node.art
    is Ps2Node.Action -> node.art
    else -> null
}

/** The Browser's fades, in BIOS frames: up from black on the way in, down to it on the way out. */
private const val BROWSER_IN = 89f
private const val BROWSER_OUT = 98f

/** Black over the whole screen, past the frame's edges, at [alpha]. */
internal fun DrawScope.ps2Dark(alpha: Float) {
    drawRect(Color.Black.copy(alpha = alpha), topLeft = Offset(-size.width * 2f, -size.height), size = Size(size.width * 5f, size.height * 3f))
}

/**
 * The orb the BIOS brings into the Browser: TEXBNAV2's glow and TEXBNAV1's heart added over the
 * chosen item. It arrives the menu's blue and whitens to (118, 118, 118) over half a second while its
 * glow opens from nothing to 111 frame pixels; moving the choice glides it to the next item.
 */
@Composable
private fun Ps2BrowserOrb(x: Float, y: Float, unit: Float, leaving: Float = -1f) {
    val glow = Ps2Assets.orbGlow.value ?: return
    val heart = Ps2Assets.orbHeart.value
    var born by remember { androidx.compose.runtime.mutableLongStateOf(0L) }
    var now by remember { mutableLongStateOf(0L) }
    // Frame by frame only while it opens (a second): settled, it moves only as the choice moves,
    // which its glide below draws, or as it leaves, which its caller draws.
    LaunchedEffect(Unit) {
        born = System.nanoTime()
        while ((System.nanoTime() - born) / 1e9f * 59.94f < ORB_OPENED) withFrameMillis { now = System.nanoTime() }
        now = System.nanoTime()
    }
    val px0 by animateFloatAsState(x, tween(250), label = "orbX")
    val py0 by animateFloatAsState(y, tween(250), label = "orbY")
    val frames = ((now - born).coerceAtLeast(0L) / 1e9f) * 59.94f
    var size = orbGlowSize(frames)
    var k = (frames / 30f).coerceIn(0f, 1f)
    var px = px0; var py = py0
    if (leaving >= 0f) {
        // Out to the main menu, as the BIOS's does from 6 frames after Circle: the light slides 260
        // frame pixels right and 19 up, setting off and slowing as a spring would (24 frames a
        // step of e), shrinks toward 75 across, and turns the menu's blue over 34 frames.
        val s = (leaving - 6f).coerceAtLeast(0f)
        val go = 1f - (1f + s / 24f) * kotlin.math.exp(-s / 24f)
        px += 260f * go
        py -= 18.7f * go
        size = 75f + (size - 75f) * kotlin.math.exp(-s / 36f)
        k = (1f - s / 34f).coerceIn(0f, 1f) * k
    }
    val r = (48f + (118f - 48f) * k) / 128f; val g = (98f + (118f - 98f) * k) / 128f; val b = (128f + (118f - 128f) * k) / 128f
    val a = (60f + (128f - 60f) * k) / 128f
    Canvas(Modifier.fillMaxSize()) {
        val tint = ColorFilter.tint(Color(r.coerceAtMost(1f), g.coerceAtMost(1f), b.coerceAtMost(1f)), BlendMode.Modulate)
        drawImage(glow, dstOffset = IntOffset(((px - size / 2f) * unit).roundToInt(), ((py - size / 2f) * unit).roundToInt()),
            dstSize = IntSize((size * unit).roundToInt().coerceAtLeast(1), (size * unit).roundToInt().coerceAtLeast(1)),
            alpha = a.coerceAtMost(1f), colorFilter = tint, blendMode = BlendMode.Plus)
        if (heart != null) {
            val hs = 4f
            drawImage(heart, dstOffset = IntOffset(((px - hs / 2f) * unit).roundToInt(), ((py - hs / 2f) * unit).roundToInt()),
                dstSize = IntSize((hs * unit).roundToInt().coerceAtLeast(1), (hs * unit).roundToInt().coerceAtLeast(1)),
                alpha = a.coerceAtMost(1f), colorFilter = tint, blendMode = BlendMode.Plus)
        }
    }
}

/** The orb's glow across, frame pixels, [f] frames after it arrives: the BIOS's measured opening. */
private fun orbGlowSize(f: Float): Float {
    val t = (f / 6f).coerceAtLeast(0f)
    val i = t.toInt()
    if (i >= ORB_GROWTH.size - 1) return ORB_GROWTH.last()
    return ORB_GROWTH[i] + (ORB_GROWTH[i + 1] - ORB_GROWTH[i]) * (t - i)
}

private val ORB_GROWTH = floatArrayOf(2f, 8f, 24f, 41f, 56f, 71f, 84f, 95f, 105f, 111f)

/** Frames until the orb has opened and whitened ([ORB_GROWTH] ends at 54, its colour at 30). */
private const val ORB_OPENED = 60f

/** Which cell a tap at frame (x, y) is on, or null. */
private fun gridHit(x: Float, y: Float, top: Int, count: Int, shape: GridShape): Int? {
    if (y < 92f || y > 392f) return null
    if (count <= Ps2Ui.GRID_COLUMNS) {
        val i = kotlin.math.floor((x - 320f) / CARD_PITCH + (count - 1) / 2f + 0.5f).toInt()
        return i.takeIf { it in 0 until count && abs(y - 240f) < 70f }
    }
    // Floored, not truncated: a tap just left of (or above) the first cell is on none.
    val col = kotlin.math.floor((x - 320f) / 86f + 2f + 0.5f).toInt()
    val row = kotlin.math.floor((y - shape.first) / shape.pitch + 0.5f).toInt()
    if (col !in 0 until Ps2Ui.GRID_COLUMNS || row !in 0 until shape.rows) return null
    val i = (top + row) * Ps2Ui.GRID_COLUMNS + col
    return i.takeIf { it < count }
}

/**
 * The name on up to two lines between [left] and the frame's right edge (the Browser's page names
 * take the row's left), each line made smaller if one word alone is still too wide.
 */
private fun DrawScope.titleTopRightAlpha(font: Ps2ComposeFont, title: String, unit: Float, alpha: Float, left: Float = 316f) {
    val width = (616f - left).coerceAtLeast(120f)
    val lines = wrap(font, title, width, 0.6f)
    val shown = if (lines.size <= 2) lines else listOf(lines[0], lines.drop(1).joinToString(" "))
    for ((k, line) in shown.withIndex()) {
        ps2TextRight(font, line, 616f, 54f + k * 18f, unit, Ps2Colors.Title.copy(alpha = alpha), fitScale(font, line, 0.6f, width))
    }
}

/** A shoulder button's mark (L1, R1): its name in a small rounded box, as the console labels them. */
private fun DrawScope.drawShoulder(name: String, x: Float, y: Float, unit: Float, font: Ps2ComposeFont) {
    val w = 24f; val h = 14f
    val scale = 0.42f
    drawRoundRect(
        Color(0xFF9A9AA0), topLeft = Offset(x * unit, y * unit), size = Size(w * unit, h * unit),
        cornerRadius = androidx.compose.ui.geometry.CornerRadius(4f * unit, 4f * unit),
        style = androidx.compose.ui.graphics.drawscope.Stroke(1.4f * unit),
    )
    // Its letters' ink in the box's middle (they sat 5 pixels high, through its top edge).
    val (inkTop, inkBottom) = font.digitRows
    ps2TextCentred(font, name, x + w / 2f, y + h / 2f - (inkTop + inkBottom) / 2f * scale, unit, Ps2Colors.Text, scale)
}

/** The time the top bars show, on PS2 Mode's clock ([Ps2Clock.now]), ticked a few times a second while its screens are up ([Ps2Overlay]). */
internal object Ps2Now {
    val millis = androidx.compose.runtime.mutableLongStateOf(Ps2Clock.now())
}

/**
 * The bar along the top as System Configuration has it, which the Browser's screens show too: the
 * date at the left and the time at the right (as Time Notation and Date Notation have them), and
 * between them the device's battery, its charge in a battery's outline and its percentage.
 */
internal fun DrawScope.ps2TopBar(font: Ps2ComposeFont, unit: Float, alpha: Float = 1f) {
    if (alpha <= 0f) return
    Ps2Clock.time.intValue; Ps2Clock.date.intValue
    val now = Ps2Now.millis.longValue
    val date = Ps2Clock.date(now)
    val time = Ps2Clock.time(now)
    ps2Text(font, date, 22f, 22f, unit, Ps2Colors.Text, BAR_SCALE, alpha)
    ps2TextRight(font, time, 620f, 22f, unit, Ps2Colors.Text, BAR_SCALE, alpha)
    val left = 22f + font.width(date, BAR_SCALE)
    val right = 620f - font.width(time, BAR_SCALE)
    ps2Battery(font, (left + right) / 2f, 22f, unit, alpha)
}

/**
 * The battery between the date and the time, centred at [cx], its text's top at [y]: an outline in
 * the lettering's grey with its dark edge, filled as far as the charge (red at a fifth or less),
 * a bolt across it while charging, and the percentage after it in the bar's lettering.
 */
private fun DrawScope.ps2Battery(font: Ps2ComposeFont, cx: Float, y: Float, unit: Float, alpha: Float) {
    val pct = com.armsx2.BatteryWatcher.percent.intValue
    if (pct < 0) return
    val charging = com.armsx2.BatteryWatcher.charging.value
    val label = "$pct%"
    val (inkTop, inkBottom) = font.digitRows
    val mid = y + (inkTop + inkBottom) / 2f * BAR_SCALE
    val h = (inkBottom - inkTop) * BAR_SCALE * 0.92f
    val w = h * 1.9f
    val nub = h * 0.16f
    val gap = 7f
    val total = w + nub + gap + font.width(label, BAR_SCALE)
    val x0 = cx - total / 2f
    val top = mid - h / 2f
    val light = Ps2Colors.Text.copy(alpha = alpha)
    val dark = Color(0xFF141414).copy(alpha = alpha)
    val radius = androidx.compose.ui.geometry.CornerRadius(2.4f * unit, 2.4f * unit)
    // The dark edge round the light outline, as the BIOS's letters have theirs.
    drawRoundRect(dark, Offset(x0 * unit, top * unit), Size(w * unit, h * unit), radius, style = androidx.compose.ui.graphics.drawscope.Stroke(3.6f * unit))
    drawRect(dark, Offset((x0 + w - 0.6f) * unit, (mid - h * 0.24f - 1f) * unit), Size((nub + 1.6f) * unit, (h * 0.48f + 2f) * unit))
    drawRoundRect(light, Offset(x0 * unit, top * unit), Size(w * unit, h * unit), radius, style = androidx.compose.ui.graphics.drawscope.Stroke(1.7f * unit))
    drawRect(light, Offset((x0 + w) * unit, (mid - h * 0.24f) * unit), Size(nub * unit, h * 0.48f * unit))
    val inset = 3f
    val fill = (w - 2f * inset) * pct / 100f
    if (fill > 0f) {
        val c = if (pct <= 20 && !charging) Color(0xFFFF6A6A) else Ps2Colors.Text
        drawRect(c.copy(alpha = alpha), Offset((x0 + inset) * unit, (top + inset) * unit), Size(fill * unit, (h - 2f * inset) * unit))
    }
    if (charging) {
        // A bolt across the middle, in the choice blue with the dark edge.
        val bx = x0 + w / 2f; val bh = h * 0.78f; val bw = bh * 0.62f
        val bolt = Path().apply {
            moveTo((bx + bw * 0.15f) * unit, (mid - bh / 2f) * unit)
            lineTo((bx - bw * 0.5f) * unit, (mid + bh * 0.08f) * unit)
            lineTo((bx - bw * 0.02f) * unit, (mid + bh * 0.08f) * unit)
            lineTo((bx - bw * 0.15f) * unit, (mid + bh / 2f) * unit)
            lineTo((bx + bw * 0.5f) * unit, (mid - bh * 0.08f) * unit)
            lineTo((bx + bw * 0.02f) * unit, (mid - bh * 0.08f) * unit)
            close()
        }
        drawPath(bolt, dark, style = androidx.compose.ui.graphics.drawscope.Stroke(2.2f * unit))
        drawPath(bolt, Ps2Colors.Choice.copy(alpha = alpha))
    }
    ps2Text(font, label, x0 + w + nub + gap, y, unit, Ps2Colors.Text, BAR_SCALE, alpha)
}

/** [text] broken into lines no wider than [width] frame pixels at [scale]. */
internal fun wrap(font: Ps2ComposeFont, text: String, width: Float, scale: Float): List<String> {
    val out = ArrayList<String>()
    var line = ""
    for (word in text.split(' ')) {
        val next = if (line.isEmpty()) word else "$line $word"
        if (font.width(next, scale) <= width || line.isEmpty()) line = next else { out += line; line = word }
    }
    if (line.isNotEmpty()) out += line
    return out
}

/** A memory card's mark, as the console shows one beside its name. */
private fun DrawScope.drawCardGlyph(x: Float, y: Float, s: Float, unit: Float) {
    drawRect(Color(0xFF202020), Offset(x * unit, y * unit), Size(s * unit, s * 0.86f * unit))
    drawRect(Color(0xFF606060), Offset((x + s * 0.18f) * unit, (y + s * 0.5f) * unit), Size(s * 0.64f * unit, s * 0.22f * unit))
}

/**
 * One Browser cell: a game's or a save's icon (turning when focused), a game's cover, or a memory
 * card. An icon stands on its row and may reach up into the one above, as the console's do; a cover
 * fills only its own row: in the rows of icons a box as tall as the row, standing where the icons
 * stand, and in [tall] rows (the Browser showing covers) a larger one.
 */
@Composable
private fun Ps2Cell(node: Ps2Node, focused: Boolean, x: Float, y: Float, unit: Float, scale: Float = 1f, tall: Boolean = false) {
    val w = 58f * scale; val h = 80f * scale
    val modifier = Modifier.offset((x - w / 2f).framePx(unit), (y - h / 2f - 6f).framePx(unit)).size(w.framePx(unit), h.framePx(unit))
    val cover = if (tall || scale > 1f) {
        val cw = 70f * scale; val ch = 88f * scale
        Modifier.offset((x - cw / 2f).framePx(unit), (y - ch / 2f).framePx(unit)).size(cw.framePx(unit), ch.framePx(unit))
    } else {
        // The icons' floor is at y + 34; a cover as tall as the row (less a gap) stands on it.
        Modifier.offset((x - 29f).framePx(unit), (y + 34f - 58f).framePx(unit)).size(58f.framePx(unit), 56f.framePx(unit))
    }
    when (node) {
        is Ps2Node.Game -> Ps2GameArt(node.game, node.game.serial, node.title, focused, modifier, coverModifier = cover)
        is Ps2Node.Folder -> when (val art = node.art) {
            // The BIOS's disc is 76 frame pixels across beside the cards.
            is Ps2Art.Disc -> Ps2DiscArt(art, focused = false, x = x, y = y, unit = unit, box = if (scale < 1f) 117f else 70f * scale)
            is Ps2Art.Card -> {
                // In a row of a few, as the Browser shows its cards; in tall rows, smaller, to fit them;
                // beside the discs, at the BIOS's size there.
                val box = (if (tall) 150f else 186f) * (if (scale < 1f) scale else 1f)
                Ps2CardIcon(focused, Modifier.offset((x - box / 2f).framePx(unit), (y - box / 2f).framePx(unit)).size(box.framePx(unit), box.framePx(unit)))
                if (art.slots.isNotEmpty()) Ps2CardSlots(art.slots, x, y + box * 0.2f + 10f, unit)
            }
            is Ps2Art.Image -> Ps2Picture(art, modifier)
            is Ps2Art.Icon -> Ps2SaveIcon(art, focused, modifier)
            is Ps2Art.Save -> Ps2SaveRefIcon(art, focused, modifier)
            is Ps2Art.Game -> Ps2GameArt(art.game, art.game.serial, node.title, focused, modifier, coverModifier = cover)
            // A game the library no longer has (its saves are still listed): a disc with its title.
            else -> Ps2DiscIcon(node.title, focused, modifier)
        }
        is Ps2Node.Action -> when (val art = node.art) {
            // A video by a picture from it, wider than an icon.
            is Ps2Art.Image -> if (art.key.startsWith("vthumb:")) {
                val vw = 80f * scale; val vh = 46f * scale
                Ps2Picture(art, Modifier.offset((x - vw / 2f).framePx(unit), (y + 30f - vh).framePx(unit)).size(vw.framePx(unit), vh.framePx(unit)))
            } else Ps2Picture(art, modifier)
            is Ps2Art.Icon -> Ps2SaveIcon(art, focused, modifier)
            is Ps2Art.Save -> Ps2SaveRefIcon(art, focused, modifier)
            is Ps2Art.Disc -> Ps2DiscArt(art, focused, x, y, unit, 70f * scale)
            else -> {}
        }
        else -> {}
    }
}

/** The slots a memory card is in ("Slot 1"), in yellow under it, so the cards in use show at a glance. */
@Composable
private fun Ps2CardSlots(slots: List<Int>, x: Float, y: Float, unit: Float) {
    val font = Ps2Assets.font.value ?: return
    val text = slots.joinToString("  ") { I18n.get(if (it == 1) "memcard.slot1" else "memcard.slot2") }
    Canvas(Modifier.fillMaxSize()) { ps2TextCentred(font, text, x, y, unit, Ps2Colors.Title, fitScale(font, text, 0.42f, 84f)) }
}

/** A save on a memory card by its own 3D icon, turning while chosen. */
@Composable
internal fun Ps2SaveRefIcon(save: Ps2Art.Save, focused: Boolean, modifier: Modifier, maxWidth: Int = 200) {
    AnimatedPs2Icon(
        key = "save:${save.ref.card.path}/${save.ref.folder}",
        load = { MemcardCovers.loadForViewer(save.ref) },
        options = MemcardCovers.COVER_OPTIONS,
        aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
        maxWidth = maxWidth,
        modifier = modifier,
        animate = focused,
    )
}

/** A save's 3D icon ([Ps2Art.Icon]), turning while chosen. */
@Composable
internal fun Ps2SaveIcon(art: Ps2Art.Icon, focused: Boolean, modifier: Modifier) {
    AnimatedPs2Icon(
        key = art.key,
        load = art.load,
        options = MemcardCovers.COVER_OPTIONS,
        aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
        maxWidth = 240,
        modifier = modifier,
        animate = focused,
    )
}

/**
 * A memory card as the Browser shows one: the BIOS's own model of the card (ICOIMAGE's ICOBPS2M),
 * still, tilted 45.86 degrees toward the viewer and turned to face it, as the BIOS draws its cards.
 */
@Composable
internal fun Ps2CardIcon(focused: Boolean, modifier: Modifier) {
    // The renderer fits the card's turning circle to the cell; this cell makes the card 74 frame pixels across.
    val context = androidx.compose.ui.platform.LocalContext.current
    AnimatedPs2Icon(
        key = "bios:ICOBPS2M",
        load = { Ps2BiosIcons.load(context, "ICOBPS2M", yaw = 0f) },
        options = CARD_OPTIONS,
        aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
        maxWidth = 200,
        modifier = modifier,
        animate = false,
    )
}

/** A disc as the Browser shows one: the BIOS's own model ([art]'s ICOIMAGE icon), lying as the cards do; turning while chosen in a list of CDs. */
@Composable
private fun Ps2DiscArt(art: Ps2Art.Disc, focused: Boolean, x: Float, y: Float, unit: Float, box: Float) {
    val context = androidx.compose.ui.platform.LocalContext.current
    AnimatedPs2Icon(
        key = "bios:${art.icon}",
        load = { Ps2BiosIcons.load(context, art.icon, yaw = 0f) },
        options = CARD_OPTIONS,
        aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
        maxWidth = 200,
        modifier = Modifier.offset((x - box / 2f).framePx(unit), (y - box / 2f).framePx(unit)).size(box.framePx(unit), box.framePx(unit)),
        animate = focused,
    )
}

/** The Browser's view of its cards: looking down on them 45.86 degrees, front on, nothing behind. */
private val CARD_OPTIONS = com.armsx2.memcard.Ps2IconRenderer.Options(
    yaw = 0f, time = 0f, background = false, anchorBottom = false, pitch = 0.8004f, fill = 0.9f, perspective = 20.4f,
)

/** A game with no memory card icon to show: a disc in its case, its title's first letters on it. */
@Composable
internal fun Ps2DiscIcon(title: String, focused: Boolean, modifier: Modifier) {
    val font = Ps2Assets.font.value
    Canvas(modifier) {
        val w = size.width; val h = size.height
        drawRect(if (focused) Color(0xFF1E2A5A) else Color(0xFF141C3C), Offset(w * 0.1f, h * 0.18f), Size(w * 0.8f, h * 0.72f))
        drawCircle(Color(0xFFB8C0D0), w * 0.3f, Offset(w * 0.5f, h * 0.52f))
        drawCircle(Color(0xFF141C3C), w * 0.07f, Offset(w * 0.5f, h * 0.52f))
        if (font != null) {
            val initials = title.split(' ').filter { it.isNotEmpty() }.take(2).joinToString("") { it.first().uppercase() }
            val unit = w / 58f
            ps2TextCentred(font, initials, 29f, 4f, unit, Color.White, 0.45f)
        }
    }
}

// ---- an item's detail ----

/** A game's detail, as the console shows a save's: the room dims blue, the icon large at the left, its options at the right. */
@Composable
internal fun Ps2DetailView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder) {
    val c = Ps2Ui.controller
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val game = (folder.art as? Ps2Art.Game)?.game
    val titleLines = wrap(font, folder.title, 260f, 0.8f).take(3)
    val listTop = 96f + 22f + titleLines.size * 26f + 30f
    // Under a finger the rows open out, as Ps2RowsView's do; the pad keeps them close.
    val pitch = if (com.armsx2.ui.common.PadInput.active.value) 30f else DETAIL_TOUCH_PITCH
    // As many rows as fit above the hint bar, with room for the chosen one's second line.
    val window = ((380f - 16f - listTop) / pitch).toInt().coerceAtLeast(3)
    val first = (focus - window / 2).coerceIn(0, max(0, items.size - window))
    var spans by remember { androidx.compose.runtime.mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    // The touch handlers are set up once per page and outlive this composition: they read the rows
    // as they are now through this (after a scroll, or the pitch changing between pad and touch,
    // taps were judged against old places: the wrong row, or none).
    val now = androidx.compose.runtime.rememberUpdatedState(DetailRows(items, first, window, focus, listTop, pitch))
    Box(
        Modifier.fillMaxSize().pointerInput(folder.key, unit) {
            detectTapGestures { p ->
                val fx = p.x / unit; val fy = p.y / unit
                if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                if (fx < 330f) return@detectTapGestures
                val r = now.value
                // Judged on the letters, a few pixels below each row's pitch top (as Ps2RowsView's).
                val ty = fy - TAP_DROP
                var y = r.top
                var i = -1
                for (k in r.first until min(r.items.size, r.first + r.window)) {
                    val h = if (k == r.focus && r.items[k].subtitle != null) r.pitch + 16f else r.pitch
                    if (ty >= y && ty < y + h) { i = k; break }
                    y += h
                }
                if (i !in r.items.indices) return@detectTapGestures
                if (i == c.levels.lastOrNull()?.focus) c.confirm() else c.setFocus(i)
            }
        }.pointerInput(folder.key, unit) {
            var dragged = 0f
            detectDragGestures(onDragStart = { dragged = 0f }) { _, d ->
                dragged += d.y / unit
                val step = now.value.pitch
                while (dragged <= -step) { c.move(0, 1); dragged += step }
                while (dragged >= step) { c.move(0, -1); dragged -= step }
            }
        },
    ) {
        val margin = LocalPs2Margin.current
        val vmargin = LocalPs2VMargin.current
        // What is shown stands on its own icon's colours, as the console shows a save (and the Icon
        // Museum its icons), easing over as it changes; without an icon, the Browser's dimmed room.
        val backdrop = if (ps2IconBackdrops()) rememberPs2Backdrop(folder.art) else null
        val lit by animateFloatAsState(if (backdrop != null) 1f else 0f, tween(400), label = "backdrop")
        val colour by rememberPs2RoomColor(folder.art)
        val veil = ps2Veil()
        Canvas(Modifier.fillMaxSize()) {
            browserRoom(unit, tint = detailShade(colour), margin = margin, colour = colour, vmargin = vmargin)
            if (backdrop != null && lit > 0f) ps2Backdrop(backdrop, unit, margin, lit, vmargin)
            ps2TopBar(font, unit)
            val cx = 470f
            ps2Faded(1f - veil) {
                (game?.serial ?: folder.subtitle)?.let { ps2TextCentred(font, it, cx, 96f, unit, Ps2Colors.Text, fitScale(font, it, 0.6f, 280f)) }
                for ((k, line) in titleLines.withIndex()) ps2TextCentred(font, line, cx, 118f + k * 26f, unit, Ps2Colors.Title, 0.8f)
                // The chosen item's second line sits under it, and the items after it make room.
                var y = listTop
                for (k in first until min(items.size, first + window)) {
                    val node = items[k]
                    val col = if (k == focus) Ps2Colors.Selected else Ps2Colors.Unselected
                    ps2TextCentred(font, node.title, cx, y, unit, col, fitScale(font, node.title, 0.75f, 280f))
                    val sub = if (k == focus) node.subtitle else null
                    if (sub != null) ps2TextCentred(font, sub, cx, y + 22f, unit, Ps2Colors.Dim, fitScale(font, sub, 0.5f, 280f))
                    y += if (sub != null) pitch + 16f else pitch
                }
            }
            spans = ps2Hints(
                font,
                buildList {
                    add(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")))
                    add(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
                    if (ps2HasOptions(items.getOrNull(focus))) add(Ps2Hint(Ps2Button.TRIANGLE, ps2OptionsLabel(items.getOrNull(focus))))
                },
                unit,
            )
        }
        val serial = game?.serial
        val iconMod = Modifier.offset(70f.framePx(unit), 110f.framePx(unit)).size(170f.framePx(unit), 236f.framePx(unit)).graphicsLayer { alpha = 1f - veil }
        // A picture: the chosen item's own (a save state's screenshot), else the list's.
        val picture = ((items.getOrNull(focus) as? Ps2Node.Action)?.art as? Ps2Art.Image) ?: (folder.art as? Ps2Art.Image)
        if (picture != null) {
            Ps2Picture(picture, Modifier.offset(30f.framePx(unit), 120f.framePx(unit)).size(270f.framePx(unit), 210f.framePx(unit)).graphicsLayer { alpha = 1f - veil })
        } else if (folder.art is Ps2Art.Card) {
            Ps2CardIcon(true, iconMod)
        } else if (folder.art is Ps2Art.Icon) {
            Ps2SaveIcon(folder.art, true, iconMod)
        } else if (folder.art is Ps2Art.Save) {
            Ps2SaveRefIcon(folder.art, true, iconMod, maxWidth = 400)
        } else if (game != null && Ps2InGame.showsIcon) {
            Ps2GameArt(game, serial, folder.title, true, iconMod, maxWidth = 400, key = "detail:$serial")
        }
    }
}

/**
 * A save's Information, as the Browser shows it on Triangle (laid out from the BIOS's own draws): the
 * card's saves still behind it, softened by two of the GS's halving passes and washed with the save's
 * own corner colours at the save's own opacity; the save's icon small beside its name, the name in
 * yellow at full size on the two lines the save splits it into; under them the BIOS's five rows a
 * size 0.69, each word ending at x 250 and its value starting at 268, 30 apart.
 */
@Composable
internal fun Ps2InfoView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder) {
    val c = Ps2Ui.controller
    val items = level.children
    var spans by remember { androidx.compose.runtime.mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val save = folder.art as? Ps2Art.Save
    val sys = rememberPs2IconSys(save)
    // The page opened over a card's saves, from its grid or from a save's own page: that grid stands
    // under it, softened ([Ps2GridSlot]); with none, the Browser's room.
    val under = ps2InfoGrid(c)
    Box(
        Modifier.fillMaxSize().pointerInput(folder.key, unit) {
            detectTapGestures { p -> if (p.y / unit > 392f) ps2HintAt(spans, p.x / unit)?.let { Ps2Ui.handle(it) } }
        },
    ) {
        val margin = LocalPs2Margin.current
        val vmargin = LocalPs2VMargin.current
        val veil = ps2Veil()
        Canvas(Modifier.fillMaxSize()) {
            if (under == null) browserRoom(unit, margin = margin, vmargin = vmargin)
            sys?.let { infoWash(it, unit, margin, vmargin) }
            val m = margin * unit
            if (!Ps2Aspect.full) {
                drawRect(Color.Black, topLeft = Offset(-m, 0f), size = Size(640f * unit + 2f * m, 56f * unit))
                drawRect(Color.Black, topLeft = Offset(-m, 392f * unit), size = Size(640f * unit + 2f * m, 56f * unit))
            }
            ps2TopBar(font, unit)
            ps2Faded(1f - veil) {
                val lines = sys?.titleLines?.takeIf { it.isNotEmpty() } ?: listOf(folder.title)
                for ((k, line) in lines.take(2).withIndex()) {
                    ps2Text(font, line, INFO_VALUE_X, 93f + 34f * k, unit, INFO_TITLE, fitScale(font, line, 1f, 640f - 12f - INFO_VALUE_X))
                }
                for ((k, node) in items.withIndex()) {
                    val y = 167.125f + 30f * k
                    ps2TextRight(font, node.title, INFO_LABEL_RIGHT, y, unit, INFO_TEXT, fitScale(font, node.title, INFO_SCALE, INFO_LABEL_RIGHT - 12f))
                    val value = node.subtitle.orEmpty()
                    if (value.isNotEmpty()) ps2Text(font, value, INFO_VALUE_X, y, unit, INFO_TEXT, fitScale(font, value, INFO_SCALE, 640f - 12f - INFO_VALUE_X))
                }
            }
            spans = ps2Hints(font, listOf(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back"))), unit)
        }
        // Small at the left of its name, about where the BIOS stands it (x 211, its foot near 152).
        save?.let { Ps2SaveRefIcon(it, true, Modifier.offset(182f.framePx(unit), 72f.framePx(unit)).size(58f.framePx(unit), 80f.framePx(unit)).graphicsLayer { alpha = 1f - veil }) }
    }
}

/** The card's grid a save's Information stands on: the nearest grid under it, or null. */
private fun ps2InfoGrid(c: Ps2Controller) = c.levels.dropLast(1).lastOrNull { (it.node as? Ps2Node.Folder)?.layout == Ps2Layout.GRID }

/**
 * A grid on its own, or [softened] under a save's Information by the BIOS's two halving passes. In
 * Full Screen the room runs on past the 4:3 frame, where the softened grid (the frame's) stops: the
 * room goes under it, out to the screen's edges, in the grid's colour.
 */
@Composable
private fun Ps2GridSlot(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, softened: Boolean) {
    val density = LocalDensity.current
    val margin = LocalPs2Margin.current
    val vmargin = LocalPs2VMargin.current
    val roomColour by rememberPs2RoomColor(ps2ArtOf(level.children.getOrNull(level.focus)))
    Canvas(Modifier.fillMaxSize()) {
        if (softened && (margin > 0f || vmargin > 0f)) browserRoom(unit, margin = margin, colour = roomColour, vmargin = vmargin)
    }
    val rx = with(density) { (INFO_BLUR_X * unit).toDp() }
    val ry = with(density) { (INFO_BLUR_Y * unit).toDp() }
    Box(Modifier.fillMaxSize().then(if (softened) Modifier.blur(rx, ry, androidx.compose.ui.draw.BlurredEdgeTreatment.Rectangle) else Modifier)) {
        Ps2GridView(font, unit, level, level.node as Ps2Node.Folder, backdrop = softened)
    }
}

/** Where a detail's rows stand this composition, for its touch handlers. */
private class DetailRows(val items: List<Ps2Node>, val first: Int, val window: Int, val focus: Int, val top: Float, val pitch: Float)

/** A detail's rows' pitch while touch is in use (30 for the pad). */
private const val DETAIL_TOUCH_PITCH = 40f

/** The Information page's text, as the BIOS colours it (GS 110, 110, 0 and 96 grey, 128 being 1.0). */
private val INFO_TITLE = Color(110f / 128f, 110f / 128f, 0f)
private val INFO_TEXT = Color(96f / 128f, 96f / 128f, 96f / 128f)
private const val INFO_SCALE = 0.6875f
private const val INFO_LABEL_RIGHT = 250f
private const val INFO_VALUE_X = 268f
/** The BIOS's two softening passes, as a blur radius in frame pixels: across, and down the field's doubled rows. */
private const val INFO_BLUR_X = 2.5f
private const val INFO_BLUR_Y = 5f

/**
 * The save's own colours over the page, corner by corner (upper left, upper right, lower left, lower
 * right, as stored: 255 full), in the BIOS's two triangles, at the save's opacity: its
 * (Cs - Cd) x FIX + Cd with FIX the save's 0-128 background alpha.
 */
private fun DrawScope.infoWash(sys: com.armsx2.memcard.Ps2IconSys, unit: Float, margin: Float, vmargin: Float = 0f) {
    val a = (sys.backgroundAlpha / 128f).coerceIn(0f, 1f)
    if (a <= 0f) return
    val m = margin * unit
    val vm = vmargin * unit
    val l = -m; val r = 640f * unit + m; val t = -vm; val b = 448f * unit + vm
    val alpha = (a * 255f).roundToInt() shl 24
    val k = sys.backgroundRaw
    val pos = floatArrayOf(l, t, r, t, l, b, r, t, l, b, r, b)
    val col = intArrayOf(alpha or k[0], alpha or k[1], alpha or k[2], alpha or k[1], alpha or k[2], alpha or k[3])
    drawIntoCanvas { cv -> cv.nativeCanvas.drawGouraud(pos, col) }
}

/** A save's icon.sys, read off its card (its title's lines, its colours), whether or not its icon draws. */
@Composable
internal fun rememberPs2IconSys(save: Ps2Art.Save?): com.armsx2.memcard.Ps2IconSys? {
    val key = save?.let { ps2IconSysKey(it) }
    // Kept once read, so a page opened again (or read ahead, [ps2PreloadIconSys]) has it from its first frame.
    val sys by androidx.compose.runtime.produceState(key?.let { Ps2IconSysCache.get(it) }, key) {
        value = save?.let { s -> Ps2IconSysCache.get(ps2IconSysKey(s)) ?: kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { ps2PreloadIconSys(s) } }
    }
    return sys
}

/** Which save's icon.sys, and since which change to the cards (a copy over it could change it). */
private fun ps2IconSysKey(save: Ps2Art.Save) = "${save.ref.card.path}/${save.ref.folder}#${Ps2Saves.changes.intValue}"

/** Read [save]'s icon.sys into the cache ahead of its page. Reads the card: off the main thread. */
internal fun ps2PreloadIconSys(save: Ps2Art.Save): com.armsx2.memcard.Ps2IconSys? {
    val key = ps2IconSysKey(save)
    Ps2IconSysCache.get(key)?.let { return it }
    return MemcardCovers.loadIconSys(save.ref)?.also { Ps2IconSysCache.put(key, it) }
}

private object Ps2IconSysCache {
    private val map = object : LinkedHashMap<String, com.armsx2.memcard.Ps2IconSys>(32, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, com.armsx2.memcard.Ps2IconSys>?) = size > 64
    }

    @Synchronized fun get(key: String): com.armsx2.memcard.Ps2IconSys? = map[key]

    @Synchronized fun put(key: String, sys: com.armsx2.memcard.Ps2IconSys) {
        map[key] = sys
    }
}

// ---- System Configuration ----

/** How wide a setting's value may be, about x 433: it ends before the up/down marker and the count under it. */
private const val VALUE_WIDTH = 300f

/** Menu Style List: where a row's name stands, d rows from the cursor (d = -3..3), the chosen one at the console's place. */
private val LIST_ROW_Y = floatArrayOf(64f, 112f, 160f, 216f, 290f, 338f, 386f)

/** A row's place [d] rows from the cursor, between the table's places while the list glides. */
private fun listRowY(d: Float): Float {
    val x = (d + 3f).coerceIn(0f, 6f)
    val i = x.toInt().coerceAtMost(5)
    return LIST_ROW_Y[i] + (LIST_ROW_Y[i + 1] - LIST_ROW_Y[i]) * (x - i)
}

/** The row a tap at [fy] lands on, in rows from the cursor (-2 to 2), or null above the rows. */
private fun listSlotAt(fy: Float): Int? = when {
    fy < 104f -> null
    fy < 156f -> -2
    fy < 208f -> -1
    fy < 284f -> 0
    fy < 332f -> 1
    else -> 2
}

@Composable
private fun Ps2ListView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level) {
    val c = Ps2Ui.controller
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val node = items.getOrNull(focus)
    val editing = c.editing
    // A settings tab's rows come from its hidden host, a frame after the tab opens. Until they do, the
    // list keeps the layout it is about to have and the room's cubes stay as they were, so neither the
    // tab's name nor the cubes jump for that frame.
    val pending = items.isEmpty() && (level.node as? Ps2Node.Folder)?.host != null
    // The GL scene draws the room behind this text, its cubes turned to the focused item.
    if (!pending) androidx.compose.runtime.SideEffect {
        Ps2Room.count = items.size.coerceAtLeast(1)
        Ps2Room.focus = focus
        Ps2Room.editing = editing != null
    }
    // Opened from the main menu, the room comes up first and its text after it, as the BIOS brings
    // them: all of it fading in over frames 80-90, the hints once it is there. Once for each time it
    // is opened: back from a list inside it, it is already up.
    val entering = remember(level) { c.levels.size <= 1 && Ps2Room.enteredLevel !== level }
    if (entering) androidx.compose.runtime.SideEffect {
        if (Ps2Room.enteredLevel !== level) {
            Ps2Room.enteredLevel = level
            Ps2Room.roomFrames = 0f
            Ps2Room.enteredAt = System.nanoTime()
            Ps2Room.entryToken++
        }
    }
    // Back out to the main menu: the text fades as the room's frames count down, the hints go at once,
    // and the main menu comes back when the scene has played the way out.
    val exiting = c.leavingSince != 0L && c.levels.size == 1
    val shown = sysconfEntry(entering, exiting)
    val title = c.levels.lastOrNull()?.node?.title.orEmpty()
    val hints = buildList {
        if (editing == null && node is Ps2Node.Setting && node.description != null) add(Ps2Hint(Ps2Button.SQUARE, str("ps2.info")))
        add(Ps2Hint(Ps2Button.CROSS, str("ps2.enter")))
        add(Ps2Hint(Ps2Button.CIRCLE, str("action.back")))
        if (ps2HasOptions(node) && editing == null) add(Ps2Hint(Ps2Button.TRIANGLE, str("ps2.options")))
    }
    var spans by remember { androidx.compose.runtime.mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    // Menu Style List: the rows glide to the cursor (from where this list was, for each list opened).
    val glider = remember(level) { androidx.compose.animation.core.Animatable(focus.toFloat()) }
    LaunchedEffect(level, focus) { glider.animateTo(focus.toFloat(), tween(160)) }
    Box(
        Modifier.fillMaxSize().pointerInput(level, unit) {
            detectTapGestures { p ->
                val fx = p.x / unit; val fy = p.y / unit
                if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                val e = c.editing
                if (e == null && Ps2ListStyle.list.value && !Ps2Ui.showInfo) {
                    // A row is chosen by a tap, and the chosen one opened by another.
                    val k = listSlotAt(fy) ?: return@detectTapGestures
                    if (k == 0) c.confirm() else c.setFocus(level.focus + k)
                    return@detectTapGestures
                }
                if (e != null && e.node.editor is Ps2Editor.Clock) {
                    // Setting the clock: a field picks it; above the value counts it on, below back.
                    val hit = editorSpans(font, e, 433f).indexOfFirst { fx in it.first..it.second }
                    when {
                        fy < 236f -> c.move(0, -1)
                        fy > 276f -> c.move(0, 1)
                        hit >= 0 && hit != e.choice -> c.move(hit - e.choice, 0)
                    }
                    return@detectTapGestures
                }
                if (e != null) {
                    // Editing: a choice laid out in a row is chosen by its word; otherwise left of
                    // the value steps back, right of it on (arrows included), and the value itself sets it.
                    val spans = editorSpans(font, e, 433f)
                    val hit = spans.indexOfFirst { fx in it.first..it.second }
                    when {
                        spans.size > 1 && hit >= 0 && fy in 236f..300f -> { e.choice = hit; c.confirm() }
                        spans.size == 1 && hit == 0 && fy in 236f..300f -> c.confirm()
                        spans.size > 1 -> c.move(if (fx < 433f) -1 else 1, 0)
                        fx < (spans.firstOrNull()?.first ?: 433f) -> c.move(-1, 0)
                        else -> c.move(1, 0)
                    }
                    return@detectTapGestures
                }
                // The item itself opens; above it steps back through the list, below it on (the
                // up/down marker's two halves, made finger-sized).
                when {
                    fy < 214f -> c.move(0, -1)
                    fy > 300f -> c.move(0, 1)
                    else -> c.confirm()
                }
            }
        }.pointerInput(level, unit) {
            var dragged = 0f
            var across = 0f
            detectDragGestures(onDragStart = { dragged = 0f; across = 0f }) { _, d ->
                // Setting the clock: drawn up or down, the field counts on or back every 16 frame
                // pixels; sideways, the next field every 40.
                if (c.editing?.node?.editor is Ps2Editor.Clock) {
                    dragged += d.y / unit
                    while (dragged <= -16f) { c.move(0, -1); dragged += 16f }
                    while (dragged >= 16f) { c.move(0, 1); dragged -= 16f }
                    across += d.x / unit
                    while (across >= 40f) { c.move(1, 0); across -= 40f }
                    while (across <= -40f) { c.move(-1, 0); across += 40f }
                    return@detectDragGestures
                }
                // Editing, a finger drawn sideways moves the value a step every 14 frame pixels.
                if (c.editing != null) {
                    across += d.x / unit
                    while (across >= 14f) { c.move(1, 0); across -= 14f }
                    while (across <= -14f) { c.move(-1, 0); across += 14f }
                    return@detectDragGestures
                }
                // A row a step: the List style's rows stand further apart than the Original's marker.
                val step = if (Ps2ListStyle.list.value) 50f else 34f
                dragged += d.y / unit
                while (dragged <= -step) { c.move(0, 1); dragged += step }
                while (dragged >= step) { c.move(0, -1); dragged -= step }
            }
        },
    ) {
        val veil = ps2Veil()
        Canvas(Modifier.fillMaxSize()) {
            // The bar along the top with the date and the time, as the console keeps them there,
            // and the battery between them.
            if (shown <= 0f) return@Canvas
            ps2TopBar(font, unit, shown)
            // The console's text block: the list's name in yellow, the item in cyan with its marker,
            // the value under it, all at the menu's size and centred where its text is.
            val cx = 433f
            val fit = { text: String, max: Float -> min(1f, max / font.width(text, 1f).coerceAtLeast(1f)) }
            val info = Ps2Ui.showInfo && node is Ps2Node.Setting && node.description != null
            val asList = Ps2ListStyle.list.value && !info && (node != null || pending)
            ps2Faded(1f - veil) {
                // Over a list, the list's name goes up above its rows.
                ps2TextCentred(font, title, cx, if (asList) 72f else 168f, unit, Ps2Colors.Title, fit(title, 380f) * (if (asList) 0.75f else 1f), shown)
                if (info && node != null) {
                    ps2TextCentred(font, node.title, cx, 214f, unit, Ps2Colors.Selected, fit(node.title, 380f) * 0.8f)
                    for ((k, line) in wrap(font, (node as Ps2Node.Setting).description.orEmpty(), 380f, 0.55f).take(6).withIndex()) {
                        ps2TextCentred(font, line, cx, 248f + k * 22f, unit, Ps2Colors.Text, 0.55f)
                    }
                } else if (asList && node != null) {
                    // Menu Style List: the chosen setting where the console shows its one, the settings around
                    // it above and below, smaller and dimmer the further they are, gliding as the cursor moves.
                    val glide = glider.value
                    val first = (glide - 2.6f).toInt().coerceAtLeast(0)
                    val last = (glide + 2.6f).toInt().coerceAtMost(items.size - 1)
                    for (i in first..last) {
                        val item = items[i]
                        val d = i - glide
                        val far = abs(d)
                        if (far > 2.6f) continue
                        val near = (1f - far).coerceIn(0f, 1f)
                        val alpha = shown * when {
                            far <= 1f -> 1f - 0.2f * far
                            far <= 2f -> 0.8f - 0.35f * (far - 1f)
                            else -> 0.45f * (1f - (far - 2f) / 0.6f)
                        }
                        val y = listRowY(d)
                        val big = fit(item.title, 330f)
                        val nameScale = min(0.62f, big) + (big - min(0.62f, big)) * near
                        val chosen = i == focus && far < 0.5f
                        val nameCol = if (!chosen) Ps2Colors.Dim else if (editing != null) Ps2Colors.Text else Ps2Colors.Selected
                        ps2TextCentred(font, item.title, cx, y, unit, nameCol, nameScale, alpha)
                        val valueY = y + 26f + 10f * near
                        when {
                            chosen && editing != null && editing.node.key == item.key -> drawEditor(font, editing, cx, 252f, unit)
                            item is Ps2Node.Setting -> item.value().let { v ->
                                val vBig = fit(v, VALUE_WIDTH)
                                ps2TextCentred(font, v, cx, valueY, unit, if (chosen) Ps2Colors.Text else Ps2Colors.Dim, min(0.48f, vBig) + (vBig - min(0.48f, vBig)) * near, alpha)
                            }
                            else -> item.subtitle?.let { v ->
                                val vBig = min(0.75f, fit(v, VALUE_WIDTH))
                                ps2TextCentred(font, v, cx, valueY, unit, Ps2Colors.Dim, min(0.45f, vBig) + (vBig - min(0.45f, vBig)) * near, alpha)
                            }
                        }
                        if (chosen && item is Ps2Node.Setting && item.mark != 0) {
                            drawCircle(if (item.mark == 1) Color(0xFF7FD4FF) else Color(0xFFFFC85A), 4f * unit, Offset((cx - font.width(item.title, nameScale) / 2f - 12f) * unit, (y + 26f) * unit))
                        }
                    }
                    if (items.size > 1 && editing == null) {
                        drawUpDown(593f, 216f, unit, shown)
                        ps2TextCentred(font, "${focus + 1}/${items.size}", 606f, 258f, unit, Ps2Colors.Dim, 0.5f, shown)
                    }
                } else {
                    // One item at a time, as the console shows them: its name, its marker and its value.
                    if (node != null) {
                        val nameCol = if (editing != null) Ps2Colors.Text else Ps2Colors.Selected
                        val nameScale = fit(node.title, 330f)
                        ps2TextCentred(font, node.title, cx, 216f, unit, nameCol, nameScale, shown)
                        if (node.title.isNotEmpty() && items.size > 1 && editing == null) {
                            drawUpDown(593f, 216f, unit, shown)
                            // Where in the list this is, under the marker, as the console numbers its
                            // cards ("/1"): a long list stays findable one item at a time.
                            ps2TextCentred(font, "${focus + 1}/${items.size}", 606f, 258f, unit, Ps2Colors.Dim, 0.5f, shown)
                        }
                        when {
                            // By key: a live list builds its items anew on every read.
                            editing != null && editing.node.key == node.key -> drawEditor(font, editing, cx, 252f, unit)
                            node is Ps2Node.Setting -> node.value().let { v -> ps2TextCentred(font, v, cx, 252f, unit, Ps2Colors.Text, fit(v, VALUE_WIDTH), shown) }
                            else -> node.subtitle?.let { v -> ps2TextCentred(font, v, cx, 252f, unit, Ps2Colors.Dim, min(0.75f, fit(v, VALUE_WIDTH)), shown) }
                        }
                        if (node is Ps2Node.Setting && node.mark != 0) {
                            drawCircle(if (node.mark == 1) Color(0xFF7FD4FF) else Color(0xFFFFC85A), 4f * unit, Offset((cx - font.width(node.title, nameScale) / 2f - 12f) * unit, 242f * unit))
                        }
                    } else if (!pending) {
                        ps2TextCentred(font, I18n.get("ps2.empty"), cx, 222f, unit, Ps2Colors.Dim, 0.8f)
                    }
                }
            }
            spans = if (shown >= 1f && !exiting) ps2Hints(font, hints, unit) else emptyList()
        }
    }
}

/**
 * How far System Configuration's text has come up: 0 until 80 frames into the room the GL scene is
 * drawing (opened from the main menu), 1 from frame 90 (the BIOS fades it in over those ten frames).
 * [fromMenu] false: already up. [exiting]: on the way out, the room's frames count down again and
 * the text goes with them; when the scene has played it out, the main menu comes back.
 */
@Composable
private fun sysconfEntry(fromMenu: Boolean, exiting: Boolean): Float {
    var shown by remember { androidx.compose.runtime.mutableFloatStateOf(if (fromMenu) 0f else 1f) }
    LaunchedEffect(exiting) {
        while (shown < 1f || exiting) {
            androidx.compose.runtime.withFrameNanos {
                shown = ((Ps2Room.roomFrames - Ps2Room.TEXT_FROM) / (Ps2Room.TEXT_TO - Ps2Room.TEXT_FROM)).coerceIn(0f, 1f)
            }
            if (exiting && Ps2Room.exitDone) { Ps2Ui.controller.finishLeaving(); break }
        }
    }
    return shown
}

/** The console's up/down marker: FNTEXOSD's cell 20, grey at alpha 106, its top left at (x, y). */
private fun DrawScope.drawUpDown(x: Float, y: Float, unit: Float, alpha: Float = 1f) {
    Ps2Assets.symbols.value?.let { sheet ->
        drawImage(sheet, srcOffset = IntOffset(4 * 32 + 3, 40), srcSize = IntSize(26, 40),
            dstOffset = IntOffset((x * unit).roundToInt(), (y * unit).roundToInt()), dstSize = IntSize((26f * unit).roundToInt(), (40f * unit).roundToInt()),
            alpha = 106f / 128f * alpha, colorFilter = ColorFilter.tint(Ps2Colors.Text, BlendMode.Modulate))
        return
    }
    val col = Color(0xFFB4B4BE)
    val up = Path().apply { moveTo(x * unit, (y - 2f) * unit); lineTo((x + 18f) * unit, (y - 2f) * unit); lineTo((x + 9f) * unit, (y - 13f) * unit); close() }
    val down = Path().apply { moveTo(x * unit, (y + 2f) * unit); lineTo((x + 18f) * unit, (y + 2f) * unit); lineTo((x + 9f) * unit, (y + 13f) * unit); close() }
    drawPath(up, col); drawPath(down, col)
}

/** A setting being changed: On and Off side by side (or a short list's choices), else the value between arrows. */
private fun DrawScope.drawEditor(font: Ps2ComposeFont, e: Ps2Controller.Editing, cx: Float, y: Float, unit: Float) {
    val scale = 1f
    when (val ed = e.node.editor) {
        is Ps2Editor.Toggle -> inlineChoices(font, listOf(I18n.get("common.on"), I18n.get("common.off")), e.choice, cx, y, unit, scale)
        is Ps2Editor.Choice -> {
            val labels = ed.labels
            val inline = labels.size <= 3 && font.width(labels.joinToString("   "), scale) < 340f
            if (inline) inlineChoices(font, labels, e.choice, cx, y, unit, scale)
            else arrows(font, labels.getOrNull(e.choice).orEmpty(), e.choice > 0, e.choice < labels.lastIndex, cx, y, unit, scale)
        }
        is Ps2Editor.Range -> arrows(font, ed.format(e.value), e.value > ed.min, e.value < ed.max, cx, y, unit, scale)
        is Ps2Editor.Step -> arrows(font, e.node.value(), true, true, cx, y, unit, scale)
        is Ps2Editor.Clock -> clockFields(font, e, cx, y, unit, scale)
        is Ps2Editor.Text -> {}
    }
}

/**
 * Clock Adjustment being set, as the console shows it: the date and time with the field being set
 * in the choice blue and the rest dim, and small marks above and below that field (for touch,
 * where Up and Down count it).
 */
private fun DrawScope.clockFields(font: Ps2ComposeFont, e: Ps2Controller.Editing, cx: Float, y: Float, unit: Float, scale: Float) {
    val millis = Ps2Clock.editing.longValue.takeIf { it != 0L } ?: return
    val parts = Ps2Clock.parts(millis)
    val field = Ps2Clock.fields().getOrNull(e.choice)
    var x = cx - parts.sumOf { font.width(it.text, scale).toDouble() }.toFloat() / 2f
    for (part in parts) {
        val w = font.width(part.text, scale)
        val chosen = part.field != null && part.field == field
        ps2Text(font, part.text, x, y, unit, if (chosen) Ps2Colors.Choice else Ps2Colors.Unselected, scale)
        if (chosen) {
            val mx = x + w / 2f
            val mark = Color(0xFFC8C8C8)
            drawPath(Path().apply { moveTo(mx * unit, (y - 6f) * unit); lineTo((mx - 7f) * unit, (y + 1f) * unit); lineTo((mx + 7f) * unit, (y + 1f) * unit); close() }, mark)
            drawPath(Path().apply { moveTo(mx * unit, (y + 40f) * unit); lineTo((mx - 7f) * unit, (y + 33f) * unit); lineTo((mx + 7f) * unit, (y + 33f) * unit); close() }, mark)
        }
        x += w
    }
}

private fun DrawScope.inlineChoices(font: Ps2ComposeFont, labels: List<String>, chosen: Int, cx: Float, y: Float, unit: Float, scale: Float) {
    val gap = 18f
    val total = labels.sumOf { font.width(it, scale).toDouble() }.toFloat() + gap * (labels.size - 1)
    var x = cx - total / 2f
    for ((k, l) in labels.withIndex()) {
        ps2Text(font, l, x, y, unit, if (k == chosen) Ps2Colors.Choice else Ps2Colors.Unselected, scale)
        x += font.width(l, scale) + gap
    }
}

private fun DrawScope.arrows(font: Ps2ComposeFont, value: String, left: Boolean, right: Boolean, cx: Float, y: Float, unit: Float, scale: Float) {
    val w = font.width(value, scale)
    ps2TextCentred(font, value, cx, y, unit, Ps2Colors.Choice, scale)
    // Finger-sized: 16 across and 22 tall, clear of the value.
    val my = y + 16f
    if (left) drawPath(Path().apply { moveTo((cx - w / 2f - 34f) * unit, my * unit); lineTo((cx - w / 2f - 16f) * unit, (my - 11f) * unit); lineTo((cx - w / 2f - 16f) * unit, (my + 11f) * unit); close() }, Color(0xFFC8C8C8))
    if (right) drawPath(Path().apply { moveTo((cx + w / 2f + 34f) * unit, my * unit); lineTo((cx + w / 2f + 16f) * unit, (my - 11f) * unit); lineTo((cx + w / 2f + 16f) * unit, (my + 11f) * unit); close() }, Color(0xFFC8C8C8))
}

/**
 * Where the editor's words sit across the frame, for touch: each choice of a row of choices, or the
 * one value between the arrows; laid out as [drawEditor] lays them.
 */
private fun editorSpans(font: Ps2ComposeFont, e: Ps2Controller.Editing, cx: Float): List<Pair<Float, Float>> {
    val scale = 1f
    fun row(labels: List<String>): List<Pair<Float, Float>> {
        val gap = 18f
        val total = labels.sumOf { font.width(it, scale).toDouble() }.toFloat() + gap * (labels.size - 1)
        var x = cx - total / 2f
        return labels.map { l -> val w = font.width(l, scale); (x - gap / 2f to x + w + gap / 2f).also { x += w + gap } }
    }
    fun one(value: String): List<Pair<Float, Float>> { val w = font.width(value, scale); return listOf(cx - w / 2f to cx + w / 2f) }
    return when (val ed = e.node.editor) {
        is Ps2Editor.Toggle -> row(listOf(I18n.get("common.on"), I18n.get("common.off")))
        is Ps2Editor.Choice -> {
            val labels = ed.labels
            if (labels.size <= 3 && font.width(labels.joinToString("   "), scale) < 340f) row(labels) else one(labels.getOrNull(e.choice).orEmpty())
        }
        is Ps2Editor.Range -> one(ed.format(e.value))
        is Ps2Editor.Step -> one(e.node.value())
        is Ps2Editor.Clock -> {
            // Each field's span, in the order [Ps2Clock.fields] counts them.
            val millis = Ps2Clock.editing.longValue.takeIf { it != 0L } ?: return emptyList()
            val parts = Ps2Clock.parts(millis)
            var x = cx - parts.sumOf { font.width(it.text, scale).toDouble() }.toFloat() / 2f
            val at = HashMap<Ps2Clock.Field, Pair<Float, Float>>()
            for (part in parts) {
                val w = font.width(part.text, scale)
                part.field?.let { at[it] = (x - 4f) to (x + w + 4f) }
                x += w
            }
            Ps2Clock.fields().mapNotNull { at[it] }
        }
        is Ps2Editor.Text -> emptyList()
    }
}

// ---- dialogs and options ----

// What fits between the top of the frame and the buttons: a longer message (release notes)
// scrolls rather than running off the screen and pushing the buttons out of it.
private const val DIALOG_MAX_LINES = 12

private fun dialogLines(font: Ps2ComposeFont, d: Ps2Controller.Dialog): List<String> {
    val all = d.message.split('\n').flatMap { wrap(font, it, 420f, 0.7f) }
    if (all.size <= DIALOG_MAX_LINES) { d.maxScroll = 0; return all }
    // A window on the message, Up and Down moving it; "..." at an edge says there is more that way.
    val max = all.size - DIALOG_MAX_LINES
    d.maxScroll = max
    val from = d.scroll.coerceIn(0, max)
    val shown = all.subList(from, from + DIALOG_MAX_LINES).toMutableList()
    if (from > 0) shown[0] = "..."
    if (from < max) shown[shown.size - 1] = "..."
    return shown
}

/** A question or a notice, and a focused item's options, over whatever is showing. */
@Composable
private fun Ps2DialogLayer(font: Ps2ComposeFont) {
    val c = Ps2Ui.controller
    val d = c.dialog
    val o = c.options
    if (d == null && o == null) return
    Ps2FrameBox { unit, _, _ ->
        Box(
            Modifier.fillMaxSize().pointerInput(d, o, unit) {
                detectTapGestures { p ->
                    val fx = p.x / unit; val fy = p.y / unit
                    if (d != null) {
                        val lines = dialogLines(font, d)
                        val by = 200f + lines.size * 13f + 20f
                        if (fy in by - 6f..by + 34f) {
                            val i = buttonAt(font, d.buttons.map { it.title }, fx)
                            if (i != null) { d.focus = i; c.confirm(); return@detectTapGestures }
                        }
                        c.back()
                    } else if (o != null) {
                        val i = optionsFirst(o) + ((fy - 160f) / 32f).toInt()
                        if (fx > 330f && fy >= 160f && i in o.options.indices && i < optionsFirst(o) + OPTIONS_SHOWN) { o.focus = i; c.confirm() } else c.back()
                    }
                }
            },
        ) {
            Canvas(Modifier.fillMaxSize()) {
                if (d != null) {
                    drawRect(Color.Black.copy(alpha = 0.55f))
                    val lines = dialogLines(font, d)
                    val top = 200f - lines.size * 13f
                    for ((k, line) in lines.withIndex()) ps2TextCentred(font, line, 320f, top + k * 26f, unit, Ps2Colors.Text, 0.7f)
                    val by = 200f + lines.size * 13f + 20f
                    val labels = d.buttons.map { it.title }
                    val scale = buttonScale(font, labels)
                    var x = 320f - buttonsWidth(font, labels, scale) / 2f
                    for ((k, l) in labels.withIndex()) {
                        ps2Text(font, l, x, by, unit, if (k == d.focus) Ps2Colors.Choice else Ps2Colors.Unselected, scale)
                        x += font.width(l, scale) + 30f
                    }
                } else if (o != null) {
                    // A window of the options, scrolling with the cursor when there are more than fit.
                    val first = optionsFirst(o)
                    val shown = min(OPTIONS_SHOWN, o.options.size)
                    drawRect(Color.Black.copy(alpha = 0.45f))
                    drawRect(Color(0xFF101030).copy(alpha = 0.9f), Offset(330f * unit, 110f * unit), Size(290f * unit, (60f + shown * 32f) * unit))
                    ps2Text(font, o.title, 344f, 118f, unit, Ps2Colors.Title, fitScale(font, o.title, 0.6f, 262f))
                    for (k in first until min(o.options.size, first + OPTIONS_SHOWN)) {
                        val opt = o.options[k]
                        ps2Text(font, opt.title, 352f, 160f + (k - first) * 32f, unit, if (k == o.focus) Ps2Colors.Selected else Ps2Colors.Unselected, fitScale(font, opt.title, 0.7f, 256f))
                    }
                    if (first > 0) drawPath(Path().apply { moveTo(600f * unit, 162f * unit); lineTo(612f * unit, 162f * unit); lineTo(606f * unit, 154f * unit); close() }, Color(0xFF9A9AA2))
                    if (first + OPTIONS_SHOWN < o.options.size) drawPath(Path().apply { moveTo(600f * unit, (150f + shown * 32f) * unit); lineTo(612f * unit, (150f + shown * 32f) * unit); lineTo(606f * unit, (158f + shown * 32f) * unit); close() }, Color(0xFF9A9AA2))
                }
            }
        }
    }
}

/** How many options the options list shows at once, and the first one shown for the cursor. */
private const val OPTIONS_SHOWN = 7
private fun optionsFirst(o: Ps2Controller.Options): Int = (o.focus - OPTIONS_SHOWN / 2).coerceIn(0, max(0, o.options.size - OPTIONS_SHOWN))

// Recovery can offer five actions. The hit boxes must use the same fit as the labels.
private fun buttonScale(font: Ps2ComposeFont, labels: List<String>): Float =
    fitScale(font, labels.joinToString(""), 0.75f, 600f - 30f * (labels.size - 1))

private fun buttonsWidth(font: Ps2ComposeFont, labels: List<String>, scale: Float) =
    labels.sumOf { font.width(it, scale).toDouble() }.toFloat() + 30f * (labels.size - 1)

private fun buttonAt(font: Ps2ComposeFont, labels: List<String>, x: Float): Int? {
    val scale = buttonScale(font, labels)
    var left = 320f - buttonsWidth(font, labels, scale) / 2f
    for ((k, l) in labels.withIndex()) {
        val w = font.width(l, scale)
        if (x in left - 12f..left + w + 12f) return k
        left += w + 30f
    }
    return null
}

// ---- panels ----
