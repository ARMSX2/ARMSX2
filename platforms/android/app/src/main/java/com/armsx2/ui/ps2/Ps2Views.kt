package com.armsx2.ui.ps2

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import com.armsx2.i18n.I18n
import com.armsx2.ui.home.LibraryKeyboard
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlin.math.max
import kotlin.math.min

// ---- Version Information's rows ----

/** Measured from the BIOS's Version Information: the title, the names' right edge, the values' left edge, the row pitch. */
private const val ROWS_TITLE_X = 443.5f
private const val ROWS_TITLE_Y = 154f
private const val ROWS_NAME_RIGHT = 427f
private const val ROWS_VALUE_LEFT = 457f
private const val ROWS_TOP = 218f
private const val ROWS_PITCH = 22f
/** The rows' pitch while touch is in use: about 6 mm on a phone, where 22 is under 4. */
private const val TOUCH_PITCH = 34f

/** Version Information's lettering: three quarters of the main menu's (measured on the BIOS's own frames). */
private const val ROWS_SCALE = 0.75f

/** The console's grey for a row not chosen, and the light grey of the chosen row's value. */
private val RowGrey = Color(0xFF585858)
private val RowValue = Color(0xFFBABABA)

/**
 * Where a list of rows sits and in what colours: beside the main menu's ring, as Version Information
 * and PS2 Mode's other lists of rows; or across the middle of the Browser, its settings page, under
 * its page names and in its lettering's colours on its lighter room.
 */
private class RowsFrame(val titleX: Float, val nameRight: Float, val valueLeft: Float, val top: Float, val bottom: Float, val name: Color, val value: Color)

/** What a row shows at its right: a setting's value, else an item's second line. */
private fun rowValue(node: Ps2Node): String? = when (node) {
    is Ps2Node.Setting -> node.value()
    is Ps2Node.Line -> null
    // A long second line is a description (Square shows it), not a value.
    else -> node.subtitle?.takeIf { it.length <= 32 }
}

/** The bottom of the space rows may use, above the hints. */
private const val ROWS_BOTTOM = 382f

/** A note in a list of rows: wrapped, in the console's quieter grey. */
private const val NOTE_SCALE = 0.55f
private const val NOTE_PITCH = 18f
private const val NOTE_WIDTH = 340f

private val BESIDE_RING = RowsFrame(ROWS_TITLE_X, ROWS_NAME_RIGHT, ROWS_VALUE_LEFT, ROWS_TOP, ROWS_BOTTOM, RowGrey, RowValue)
private val IN_BROWSER = RowsFrame(320f, 306f, 336f, 100f, ROWS_BOTTOM, Ps2Colors.Unselected, Ps2Colors.Text)
private const val NOTE_TOP = 10f
/** How far below a row's pitch top a tap is measured from (see Ps2RowsView's itemAt). */
internal const val TAP_DROP = 5f

/** What one item takes in a list of rows: a row, or a note's wrapped lines. */
private class RowBlock(val index: Int, val lines: List<String>?, val height: Float)

/**
 * A list in Version Information's style: beside the main menu's ring of orbs, the list's name in
 * yellow, then a row per item, its name right-aligned against its value, the chosen one in cyan.
 * A list with no values centres its names under the title; a note ([Ps2Node.Line]) is wrapped in
 * grey. More rows than fit scroll with the cursor. Square shows the chosen item's description in
 * place of the rows.
 */
@Composable
internal fun Ps2RowsView(
    font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder,
    /** The Browser's settings page: the rows across its middle under its page names, no title of their own. */
    inBrowser: Boolean = false,
    /** A list opened from the Browser: its room, the top bar and the list's name drawn here too. */
    ownRoom: Boolean = false,
    /** How far left a row's name may reach (frame x): something stands left of the rows. */
    nameLeft: Float = 0f,
    /** A tap above the rows (the Browser's page names), at frame x. */
    onTopTap: ((Float) -> Unit)? = null,
) {
    val g = if (inBrowser) IN_BROWSER else BESIDE_RING
    val roomColour by if (ownRoom) rememberPs2RoomColor(null) else NO_ROOM_COLOUR
    val margin = LocalPs2Margin.current
    val vmargin = LocalPs2VMargin.current
    val c = Ps2Ui.controller
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val node = items.getOrNull(focus)
    val editing = c.editing
    // A list filled as it opens may start on a note: the cursor goes to the first item to choose.
    if (node is Ps2Node.Line) {
        val first = items.indexOfFirst { it !is Ps2Node.Line }
        if (first >= 0) androidx.compose.runtime.SideEffect { level.focus = first }
    }
    val values = items.map { rowValue(it) }
    val twoColumns = values.any { !it.isNullOrEmpty() }
    // Under a finger the rows open out to a pitch a fingertip can choose between; with the pad
    // they keep the BIOS's own close one.
    val pitch = if (com.armsx2.ui.common.PadInput.active.value) ROWS_PITCH else TOUCH_PITCH
    // Kept while the notes read the same: a live list (a settings tab) gives new rows on every read,
    // and keyed on them the notes were wrapped again, letter by letter, on every frame drawn.
    val noteTexts = items.map { (it as? Ps2Node.Line)?.title }
    val blocks = remember(noteTexts, font, pitch) {
        items.mapIndexed { i, item ->
            if (item is Ps2Node.Line) {
                // Wrapped to the list's side of the screen, clear of the ring, with room above it
                // for the full-size row before it, whose letters reach below its pitch.
                val lines = item.title.split('\n').flatMap { wrap(font, it, NOTE_WIDTH, NOTE_SCALE).ifEmpty { listOf("") } }
                RowBlock(i, lines, lines.size * NOTE_PITCH + NOTE_TOP + 4f)
            } else {
                RowBlock(i, null, pitch)
            }
        }
    }
    // Scrolled so the chosen item is in sight, the list's end not past the bottom.
    val tops = FloatArray(blocks.size)
    var acc = 0f
    for ((k, b) in blocks.withIndex()) { tops[k] = acc; acc += b.height }
    val total = acc
    val room = g.bottom - g.top
    val scroll = remember(folder.key) { floatArrayOf(0f) }
    if (blocks.isNotEmpty()) {
        val ft = tops[focus]; val fb = ft + blocks[focus].height
        if (ft < scroll[0]) scroll[0] = ft
        if (fb > scroll[0] + room) scroll[0] = fb - room
        scroll[0] = scroll[0].coerceIn(0f, max(0f, total - room))
    }
    val description = when (node) {
        is Ps2Node.Setting -> node.description
        is Ps2Node.Action -> node.description ?: node.subtitle?.takeIf { it.length > 32 }
        is Ps2Node.Folder -> node.subtitle?.takeIf { it.length > 32 }
        else -> null
    }
    val info = Ps2Ui.showInfo && description != null
    val hints = buildList {
        if (description != null) add(Ps2Hint(Ps2Button.SQUARE, I18n.get("ps2.info")))
        if (node != null && node !is Ps2Node.Line) add(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")))
        add(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
        if (editing == null && ps2HasOptions(node)) add(Ps2Hint(Ps2Button.TRIANGLE, I18n.get("ps2.options")))
    }
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    // The touch handlers below are set up once per list and outlive this composition: they read the
    // rows as they are now through this, not as they were when the list opened (after a scroll, or
    // the pitch changing between pad and touch, taps were judged against old places: the wrong row,
    // or none).
    val now = androidx.compose.runtime.rememberUpdatedState(Triple(tops, blocks, items))
    // A row's letters sit below the top of its pitch, and a finger lands a little lower than the eye
    // aims: the row under a tap is judged from a few pixels down, not from the pitch's top edge.
    fun itemAt(fy: Float): Int? {
        val (tops, blocks, _) = now.value
        val y = fy - g.top + scroll[0] - TAP_DROP
        if (fy < g.top || fy > g.bottom + TAP_DROP) return null
        for ((k, b) in blocks.withIndex()) if (y >= tops[k] && y < tops[k] + b.height) return b.index
        return null
    }
    Box(
        Modifier.fillMaxSize()
            .pointerInput(level, unit) {
                detectTapGestures(
                    onTap = { p ->
                        val fx = p.x / unit; val fy = p.y / unit
                        if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                        if (onTopTap != null && fy < g.top - 8f) { onTopTap(fx); return@detectTapGestures }
                        val e = c.editing
                        if (e != null) {
                            // The value itself sets it; left of it (its arrow included) steps back,
                            // right of it on.
                            val (x0, x1) = rowEditorSpan(font, e, g.valueLeft)
                            when {
                                fx < x0 -> c.move(-1, 0)
                                fx > x1 -> c.move(1, 0)
                                else -> c.confirm()
                            }
                            return@detectTapGestures
                        }
                        val i = itemAt(fy) ?: return@detectTapGestures
                        if (now.value.third.getOrNull(i) is Ps2Node.Line) return@detectTapGestures
                        if (i == c.levels.lastOrNull()?.focus) c.confirm() else c.setFocus(i)
                    },
                    onLongPress = { p ->
                        val i = itemAt(p.y / unit) ?: return@detectTapGestures
                        c.setFocus(i)
                        c.openOptions()
                    },
                )
            }
            .pointerInput(level, unit) {
                var dragged = 0f
                var across = 0f
                detectDragGestures(onDragStart = { dragged = 0f; across = 0f }) { _, d ->
                    // Editing, a finger drawn sideways moves the value a step every 14 frame pixels.
                    if (c.editing != null) {
                        across += d.x / unit
                        while (across >= 14f) { c.move(1, 0); across -= 14f }
                        while (across <= -14f) { c.move(-1, 0); across += 14f }
                        return@detectDragGestures
                    }
                    dragged += d.y / unit
                    val step = now.value.second.firstOrNull { it.lines == null }?.height ?: ROWS_PITCH
                    while (dragged <= -step) { c.move(0, 1); dragged += step }
                    while (dragged >= step) { c.move(0, -1); dragged -= step }
                }
            },
    ) {
        val veil = ps2Veil()
        Canvas(Modifier.fillMaxSize()) {
            val title = folder.title
            if (ownRoom) {
                browserRoom(unit, margin = margin, colour = roomColour, vmargin = vmargin)
                ps2TopBar(font, unit)
                ps2Text(font, title, 24f, 54f, unit, Ps2Colors.Text, fitScale(font, title, 0.6f, 560f))
            }
            ps2Faded(1f - veil) {
                if (!inBrowser) ps2TextCentred(font, title, g.titleX, ROWS_TITLE_Y + 4f, unit, Ps2Colors.Title, fitScale(font, title, ROWS_SCALE, 380f))
                if (!inBrowser) folder.subtitle?.takeIf { it.length <= 40 }?.let { sub ->
                    ps2TextCentred(font, sub, g.titleX, ROWS_TITLE_Y + 30f, unit, Ps2Colors.Dim, fitScale(font, sub, 0.55f, 380f))
                }
                if (info && node != null && description != null) {
                    ps2TextCentred(font, node.title, g.titleX, g.top, unit, Ps2Colors.Selected, fitScale(font, node.title, 0.8f, 400f))
                    for ((k, line) in wrap(font, description, NOTE_WIDTH, NOTE_SCALE).take(9).withIndex()) {
                        ps2TextCentred(font, line, g.titleX, g.top + 30f + k * NOTE_PITCH, unit, Ps2Colors.Text, NOTE_SCALE)
                    }
                } else {
                    if (items.isEmpty()) ps2TextCentred(font, I18n.get("ps2.empty"), g.titleX, g.top, unit, g.name, ROWS_SCALE)
                    for ((k, b) in blocks.withIndex()) {
                        val y = g.top + tops[k] - scroll[0]
                        if (y + b.height < g.top - 1f || y > g.bottom - 4f) continue
                        val item = items[b.index]
                        val lines = b.lines
                        if (lines != null) {
                            for ((n, l) in lines.withIndex()) {
                                val ly = y + NOTE_TOP + n * NOTE_PITCH
                                if (ly < g.top - 1f || ly > g.bottom - 12f) continue
                                ps2TextCentred(font, l, g.titleX, ly, unit, Ps2Colors.Dim, NOTE_SCALE)
                            }
                            continue
                        }
                        val on = b.index == focus
                        val nameCol = if (on) Ps2Colors.Selected else g.name
                        if (twoColumns) {
                            val s = fitScale(font, item.title, ROWS_SCALE, if (nameLeft > 0f) min(300f, g.nameRight - nameLeft) else 300f)
                            ps2TextRight(font, item.title, g.nameRight, y, unit, nameCol, s)
                            // By key: a live list builds its rows anew on every read, so the row being
                            // changed is never the same object as the one Cross opened.
                            if (on && editing != null && editing.node.key == item.key) {
                                drawRowEditor(font, editing, y, unit, g.valueLeft)
                            } else {
                                values[b.index]?.let { v ->
                                    ps2Text(font, v, g.valueLeft, y, unit, if (on) g.value else g.name, fitScale(font, v, ROWS_SCALE, 616f - g.valueLeft))
                                }
                            }
                        } else {
                            ps2TextCentred(font, item.title, g.titleX, y, unit, nameCol, fitScale(font, item.title, ROWS_SCALE, 380f))
                        }
                        if (item is Ps2Node.Setting && item.mark != 0) {
                            drawCircle(if (item.mark == 1) Color(0xFF7FD4FF) else Color(0xFFFFC85A), 3.5f * unit, Offset((g.valueLeft - 15f) * unit, (y + 12f) * unit))
                        }
                    }
                    // More above or below: the console's up/down marks at the list's right.
                    if (scroll[0] > 0.5f) moreMark(620f, g.top + 6f, up = true, unit = unit)
                    if (scroll[0] < total - room - 0.5f) moreMark(620f, g.bottom - 8f, up = false, unit = unit)
                }
            }
            spans = ps2Hints(font, hints, unit)
        }
    }
}

/** What a row's editor shows: the value, and whether it can step back and on. */
private fun rowEditorValue(e: Ps2Controller.Editing): Triple<String, Boolean, Boolean> =
    when (val ed = e.node.editor) {
        is Ps2Editor.Toggle -> Triple(I18n.get(if (e.choice == 0) "common.on" else "common.off"), e.choice > 0, e.choice < 1)
        is Ps2Editor.Choice -> Triple(ed.labels.getOrNull(e.choice).orEmpty(), e.choice > 0, e.choice < ed.labels.lastIndex)
        is Ps2Editor.Range -> Triple(ed.format(e.value), e.value > ed.min, e.value < ed.max)
        is Ps2Editor.Step -> Triple(e.node.value(), true, true)
        is Ps2Editor.Clock -> Triple(Ps2Clock.editing.longValue.takeIf { it != 0L }?.let { Ps2Clock.dateTime(it) }.orEmpty(), true, true)
        is Ps2Editor.Text -> Triple("", false, false)
    }

/** Where a row editor's value runs across the frame, for touch. */
private fun rowEditorSpan(font: Ps2ComposeFont, e: Ps2Controller.Editing, valueLeft: Float = ROWS_VALUE_LEFT): Pair<Float, Float> {
    val label = rowEditorValue(e).first
    val x = valueLeft + 22f
    val w = font.width(label, fitScale(font, label, ROWS_SCALE, 616f - x - 26f))
    return x to x + w
}

/** A setting being changed in a row: its value between arrows, in the choice blue. */
private fun DrawScope.drawRowEditor(font: Ps2ComposeFont, e: Ps2Controller.Editing, y: Float, unit: Float, valueLeft: Float = ROWS_VALUE_LEFT) {
    val (label, left, right) = rowEditorValue(e)
    // Room for finger-sized arrows either side.
    val x = valueLeft + 22f
    val s = fitScale(font, label, ROWS_SCALE, 616f - x - 26f)
    ps2Text(font, label, x, y, unit, Ps2Colors.Choice, s)
    val my = y + 12f
    val w = font.width(label, s)
    val grey = Color(0xFFC8C8C8)
    if (left) drawPath(Path().apply { moveTo((x - 20f) * unit, my * unit); lineTo((x - 6f) * unit, (my - 9f) * unit); lineTo((x - 6f) * unit, (my + 9f) * unit); close() }, grey)
    if (right) drawPath(Path().apply { moveTo((x + w + 20f) * unit, my * unit); lineTo((x + w + 6f) * unit, (my - 9f) * unit); lineTo((x + w + 6f) * unit, (my + 9f) * unit); close() }, grey)
}

private fun DrawScope.moreMark(x: Float, y: Float, up: Boolean, unit: Float) {
    val col = Color(0xFF9A9AA2)
    val p = if (up) Path().apply { moveTo((x - 7f) * unit, (y + 6f) * unit); lineTo((x + 7f) * unit, (y + 6f) * unit); lineTo(x * unit, (y - 3f) * unit); close() }
    else Path().apply { moveTo((x - 7f) * unit, (y - 6f) * unit); lineTo((x + 7f) * unit, (y - 6f) * unit); lineTo(x * unit, (y + 3f) * unit); close() }
    drawPath(p, col)
}

/** [text] at [scale], made smaller if it would run wider than [max] frame pixels. */
internal fun fitScale(font: Ps2ComposeFont, text: String, scale: Float, max: Float): Float {
    val w = font.width(text, scale)
    return if (w <= max || w <= 0f) scale else scale * max / w
}

/** What Triangle's hint says on [node]: the one thing it does there when that is direct, else Options. */
internal fun ps2OptionsLabel(node: Ps2Node?): String {
    val own = when (node) {
        is Ps2Node.Action -> node.options
        is Ps2Node.Setting -> node.options
        is Ps2Node.Folder -> node.options
        else -> emptyList()
    } + Ps2Ui.controller.listTools()
    return own.singleOrNull()?.takeIf { it.direct }?.title ?: I18n.get("ps2.options")
}

/** Whether Triangle has anything to offer on [node] (its own options, or the open list's). */
internal fun ps2HasOptions(node: Ps2Node?): Boolean {
    val own = when (node) {
        is Ps2Node.Setting -> node.options.isNotEmpty()
        is Ps2Node.Action -> node.options.isNotEmpty()
        is Ps2Node.Folder -> node.options.isNotEmpty()
        is Ps2Node.Game -> true
        else -> false
    }
    return own || Ps2Ui.controller.listTools().isNotEmpty()
}

// ---- a page to read ----

private const val PAGE_LEFT = 56f
private const val PAGE_WIDTH = 528f
private const val PAGE_TOP = 92f
private const val PAGE_BOTTOM = 380f

/** One line of a laid-out page: text at a scale and colour, or a picture, and the item it belongs to. */
private class PageRow(val item: Int, val text: String?, val image: Ps2Art.Image?, val scale: Float, val color: Color, val height: Float, val centred: Boolean)

/**
 * A page (News, About, a description) in the console's lettering: its name in yellow at the top,
 * its paragraphs under it, pictures between them, and any item to act on (a link) in grey, cyan
 * while chosen. The ring of orbs turns behind it, dimmed. Up and Down step through the page.
 */
@Composable
internal fun Ps2TextView(
    font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder,
    /** A page opened from the Browser: in its room, dimmed as a detail is, under the top bar, named as its screens are. */
    inBrowser: Boolean = false,
) {
    val c = Ps2Ui.controller
    val roomColour by if (inBrowser) rememberPs2RoomColor(null) else NO_ROOM_COLOUR
    val margin = LocalPs2Margin.current
    val vmargin = LocalPs2VMargin.current
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    // Kept while the page reads the same (a live page gives new items on every read; see Ps2RowsView).
    val pageText = items.map { n ->
        when (n) {
            is Ps2Node.Line -> "L${n.style}|${n.image?.key}|${n.title}"
            else -> "I|${n.title}|${n.subtitle}"
        }
    }
    val rows = remember(pageText, font) {
        val out = ArrayList<PageRow>()
        for ((i, node) in items.withIndex()) {
            when {
                node is Ps2Node.Line && node.image != null -> out += PageRow(i, null, node.image, 1f, Color.White, 170f, true)
                node is Ps2Node.Line -> {
                    val (scale, color) = when (node.style) {
                        Ps2LineStyle.HEADING -> 0.75f to Ps2Colors.Title
                        Ps2LineStyle.DIM -> 0.55f to Ps2Colors.Dim
                        else -> 0.6f to Ps2Colors.Text
                    }
                    val lines = node.title.split('\n').flatMap { wrap(font, it, PAGE_WIDTH, scale).ifEmpty { listOf("") } }
                    for (l in lines) out += PageRow(i, l, null, scale, color, 40f * scale * 0.78f, false)
                    out += PageRow(i, null, null, scale, color, 8f, false)
                }
                else -> {
                    out += PageRow(i, node.title, null, 0.75f, Ps2Colors.Unselected, 30f, true)
                    node.subtitle?.let { out += PageRow(i, it, null, 0.5f, Ps2Colors.Dim, 22f, true) }
                    out += PageRow(i, null, null, 0.6f, Color.White, 6f, false)
                }
            }
        }
        out
    }
    // The page keeps where it was scrolled; moving to another item brings that item into sight, and
    // past the first or last item the presses (or a finger) scroll the rest of the page.
    val total = rows.sumOf { it.height.toDouble() }.toFloat()
    val room = PAGE_BOTTOM - PAGE_TOP
    val node = items.getOrNull(focus)
    val shownFocus = remember(folder.key) { intArrayOf(-1) }
    var scroll = Ps2Ui.pageScroll[folder.key] ?: 0f
    if (focus != shownFocus[0] && node != null && node !is Ps2Node.Line) {
        val top = rows.takeWhile { it.item < focus }.sumOf { it.height.toDouble() }.toFloat()
        val bottom = top + rows.filter { it.item == focus }.sumOf { it.height.toDouble() }.toFloat()
        if (top < scroll) scroll = top - 8f
        if (bottom > scroll + room) scroll = bottom - room + 8f
    }
    shownFocus[0] = focus
    val end = remember(folder.key) { floatArrayOf(0f) }
    end[0] = max(0f, total - room)
    scroll = scroll.coerceIn(0f, end[0])
    if (Ps2Ui.pageScroll[folder.key] != scroll) androidx.compose.runtime.SideEffect { Ps2Ui.pageScroll[folder.key] = scroll }
    // The tap handler is set up once per page and outlives this composition: it reads the page's
    // rows and scroll as they are now through this (after a scroll, taps were judged unscrolled).
    val page = androidx.compose.runtime.rememberUpdatedState(Triple(rows, items, scroll))
    val hints = buildList {
        if (node != null && node !is Ps2Node.Line) add(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")))
        add(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
        if (ps2HasOptions(node)) add(Ps2Hint(Ps2Button.TRIANGLE, I18n.get("ps2.options")))
    }
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    Box(
        Modifier.fillMaxSize()
            .pointerInput(level, unit) {
                detectTapGestures { p ->
                    val fx = p.x / unit; val fy = p.y / unit
                    if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                    // A tap on an item to act on picks it (and a second tap acts); elsewhere the
                    // top half steps back through the page and the bottom half on.
                    val (pageRows, pageItems, pageScroll) = page.value
                    var y = PAGE_TOP - pageScroll
                    for (r in pageRows) {
                        if (fy in y..(y + r.height) && pageItems.getOrNull(r.item) !is Ps2Node.Line) {
                            if (r.item == c.levels.lastOrNull()?.focus) c.confirm() else c.setFocus(r.item)
                            return@detectTapGestures
                        }
                        y += r.height
                    }
                    if (fy < 224f) c.move(0, -1) else c.move(0, 1)
                }
            }
            .pointerInput(level, unit) {
                // A finger moves the page with it.
                detectDragGestures { _, d ->
                    val now = Ps2Ui.pageScroll[folder.key] ?: 0f
                    Ps2Ui.pageScroll[folder.key] = (now - d.y / unit).coerceIn(0f, end[0])
                }
            },
    ) {
        val veil = ps2Veil()
        Canvas(Modifier.fillMaxSize()) {
            if (inBrowser) {
                browserRoom(unit, tint = detailShade(roomColour), margin = margin, colour = roomColour, vmargin = vmargin)
                ps2TopBar(font, unit)
                ps2Text(font, folder.title, 24f, 54f, unit, Ps2Colors.Text, fitScale(font, folder.title, 0.6f, 560f))
            } else {
                drawRect(Color.Black.copy(alpha = 0.72f))
                ps2TextCentred(font, folder.title, 320f, 40f, unit, Ps2Colors.Title, fitScale(font, folder.title, 0.9f, 560f))
            }
            ps2Faded(1f - veil) {
                var y = PAGE_TOP - scroll
                for (r in rows) {
                    if (y + r.height >= PAGE_TOP - 4f && y <= PAGE_BOTTOM && r.text != null) {
                        val col = if (items.getOrNull(r.item) !is Ps2Node.Line && r.item == focus && r.scale > 0.6f) Ps2Colors.Selected else r.color
                        if (r.centred) ps2TextCentred(font, r.text, 320f, y, unit, col, fitScale(font, r.text, r.scale, PAGE_WIDTH))
                        else ps2Text(font, r.text, PAGE_LEFT, y, unit, col, r.scale)
                    }
                    y += r.height
                }
                if (scroll > 0f) moreMark(612f, PAGE_TOP + 4f, up = true, unit = unit)
                if (scroll < total - room - 1f) moreMark(612f, PAGE_BOTTOM - 4f, up = false, unit = unit)
            }
            spans = ps2Hints(font, hints, unit)
        }
        // Pictures, in their rows, cut off at the page's edges as its text is: one half in sight
        // never covers the hints below the page or the title above it.
        Box(
            Modifier.fillMaxSize().drawWithContent {
                clipRect(top = PAGE_TOP * unit, bottom = PAGE_BOTTOM * unit) { this@drawWithContent.drawContent() }
            },
        ) {
            var y = PAGE_TOP - scroll
            for (r in rows) {
                val img = r.image
                if (img != null && y + r.height >= PAGE_TOP && y <= PAGE_BOTTOM) {
                    Ps2Picture(img, Modifier.offset(170f.framePx(unit), (y + 4f).framePx(unit)).size(300f.framePx(unit), (r.height - 8f).framePx(unit)))
                }
                y += r.height
            }
        }
    }
}

/** [text] as a page's lines: a paragraph per blank-line-separated block, long ones split between sentences. */
internal fun ps2Paragraphs(key: String, text: String, style: Ps2LineStyle = Ps2LineStyle.BODY): List<Ps2Node.Line> {
    val out = ArrayList<Ps2Node.Line>()
    val blocks = text.replace("\r", "").split(Regex("\n\\s*\n")).map { it.trim() }.filter { it.isNotEmpty() }
    for ((b, block) in blocks.withIndex()) {
        if (block.length <= 420) {
            out += Ps2Node.Line("$key.$b", block, style)
            continue
        }
        // Long blocks break between sentences, so no one step of the page is taller than the screen.
        var chunk = StringBuilder()
        var n = 0
        for (sentence in block.split(Regex("(?<=[.!?])\\s+"))) {
            if (chunk.isNotEmpty() && chunk.length + sentence.length > 380) {
                out += Ps2Node.Line("$key.$b.${n++}", chunk.toString(), style)
                chunk = StringBuilder()
            }
            if (chunk.isNotEmpty()) chunk.append(' ')
            chunk.append(sentence)
        }
        if (chunk.isNotEmpty()) out += Ps2Node.Line("$key.$b.${n}", chunk.toString(), style)
    }
    return out
}

// ---- pictures ----

/** A picture ([Ps2Art.Image]) loaded off the main thread and kept while it is shown; nothing while it loads. */
@Composable
internal fun Ps2Picture(art: Ps2Art.Image, modifier: Modifier) {
    // A grid's cells are reused as it scrolls: keyed by the picture, a cell never shows the picture
    // it had a moment ago (every pack showing one game's cover) while its own loads.
    androidx.compose.runtime.key(art.key) {
        val bitmap by produceState(Ps2PictureCache.get(art.key), art.key) {
            if (value == null) value = withContext(Dispatchers.IO) { runCatching { art.load() }.getOrNull() }?.also { Ps2PictureCache.put(art.key, it) }
        }
        // No early return inside key(): R8 cannot dex the marker the compiler leaves for it.
        bitmap?.let { b ->
            val image = remember(b) { b.asImageBitmap() }
            Image(image, contentDescription = null, modifier = modifier, contentScale = ContentScale.Fit)
        }
    }
}

/** Pictures already loaded, so scrolling back through a long grid shows them at once. */
private object Ps2PictureCache {
    private val cache = object : android.util.LruCache<String, Bitmap>(24 * 1024 * 1024) {
        override fun sizeOf(key: String, value: Bitmap) = value.allocationByteCount
    }
    fun get(key: String): Bitmap? = cache.get(key)
    fun put(key: String, bitmap: Bitmap) { cache.put(key, bitmap) }
}

// ---- the keyboard ----

/**
 * The app's keyboard ([LibraryKeyboard]) as PS2 Mode draws it: the room dimmed, what the text is for
 * in yellow, what is typed in white on a dark band, and the keys in the console's lettering, the
 * chosen one in cyan under a soft light. The keyboard's own code keeps the keys, the cursor and the
 * pad; a tap on a key presses it.
 */
@Composable
internal fun Ps2KeyboardOverlay() {
    val font = Ps2Assets.font.value ?: return
    val kb = LibraryKeyboard
    val rows = kb.rows
    val text = kb.text.value
    val shown = if (kb.password.value) "*".repeat(text.length) else text
    var blink by remember { mutableLongStateOf(0L) }
    LaunchedEffect(Unit) { while (true) { blink = System.currentTimeMillis(); delay(400) } }
    // Drawn over every screen rather than inside PS2 Mode's own (Ps2Layers), so held left to right
    // here too: in Arabic or Persian its rows of keys came out reversed.
    androidx.compose.runtime.CompositionLocalProvider(
        androidx.compose.ui.platform.LocalLayoutDirection provides androidx.compose.ui.unit.LayoutDirection.Ltr,
    ) {
        Ps2FrameBox { unit, _, _ ->
            val layout = remember(rows) { keyLayout(rows) }
            var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
            Box(
                Modifier.fillMaxSize().pointerInput(rows, unit) {
                    detectTapGestures { p ->
                        val fx = p.x / unit; val fy = p.y / unit
                        if (fy > 392f) {
                            when (ps2HintAt(spans, fx)) {
                                Ps2Button.SQUARE -> kb.backspace()
                                Ps2Button.CROSS -> kb.press()
                                Ps2Button.CIRCLE -> kb.close()
                                else -> {}
                            }
                            return@detectTapGestures
                        }
                        val hit = layout.firstOrNull { fx in it.x0..it.x1 && fy in it.y0..it.y1 } ?: return@detectTapGestures
                        kb.row.intValue = hit.row
                        kb.col.intValue = hit.col
                        kb.pressKey(rows[hit.row][hit.col])
                    }
                },
            ) {
                Canvas(Modifier.fillMaxSize()) {
                    drawRect(Color.Black.copy(alpha = 0.9f))
                    val hint = kb.hint
                    ps2TextCentred(font, hint, 320f, 64f, unit, Ps2Colors.Title, fitScale(font, hint, 0.8f, 560f))
                    // The typed text on its band, its end always in sight.
                    drawRect(Color(0xFF0E0E22), Offset(70f * unit, 104f * unit), Size(500f * unit, 38f * unit))
                    drawRect(Color(0xFF4A4A6A), Offset(70f * unit, 104f * unit), Size(500f * unit, 38f * unit), style = androidx.compose.ui.graphics.drawscope.Stroke(1.2f * unit))
                    val scale = 0.75f
                    var visible = shown
                    while (visible.isNotEmpty() && font.width(visible, scale) > 470f) visible = visible.drop(1)
                    ps2Text(font, visible, 82f, 105f, unit, Color.White, scale)
                    if ((blink / 400) % 2 == 0L) {
                        val cx = 82f + font.width(visible, scale) + 1f
                        drawRect(Ps2Colors.Selected, Offset(cx * unit, 112f * unit), Size(2.5f * unit, 24f * unit))
                    }
                    val r = kb.row.intValue; val cc = kb.col.intValue
                    for (k in layout) {
                        val key = rows[k.row][k.col]
                        val on = k.row == r && k.col == cc
                        val cx = (k.x0 + k.x1) / 2f; val cy = (k.y0 + k.y1) / 2f
                        if (on) {
                            val rad = max(k.x1 - k.x0, k.y1 - k.y0) * 0.75f * unit
                            drawCircle(
                                Brush.radialGradient(listOf(Color.White.copy(alpha = 0.32f), Color.White.copy(alpha = 0f)), center = Offset(cx * unit, cy * unit), radius = rad),
                                radius = rad, center = Offset(cx * unit, cy * unit),
                            )
                        }
                        val label = kb.glyphOf(key)
                        val lit = key == LibraryKeyboard.SHIFT && kb.shifted.value
                        val col = when { on -> Ps2Colors.Selected; lit -> Ps2Colors.Choice; else -> Color(0xFF9A9A9A) }
                        val s = fitScale(font, label, if (label.length > 1) 0.6f else 0.8f, k.x1 - k.x0 - 6f)
                        ps2TextCentred(font, label, cx, cy - 20f * s, unit, col, s)
                    }
                    spans = ps2Hints(
                        font,
                        listOf(
                            Ps2Hint(Ps2Button.SQUARE, I18n.get("action.delete")),
                            Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")),
                            Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")),
                        ),
                        unit,
                    )
                }
            }
        }
    }
}

private class KeyBox(val row: Int, val col: Int, val x0: Float, val y0: Float, val x1: Float, val y1: Float)

/** Where each key sits in the frame: the rows down from under the text, each spread by the keys' widths. */
private fun keyLayout(rows: List<List<String>>): List<KeyBox> {
    val out = ArrayList<KeyBox>()
    val left = 70f; val right = 570f
    val top = 160f; val pitch = 44f
    for ((r, keys) in rows.withIndex()) {
        val weights = keys.map { keyWeight(it) }
        val total = weights.sum()
        var x = left
        for ((c, k) in keys.withIndex()) {
            val w = (right - left) * weights[c] / total
            out += KeyBox(r, c, x, top + r * pitch, x + w, top + r * pitch + pitch - 4f)
            x += w
        }
    }
    return out
}

private fun keyWeight(key: String): Float = when (key) {
    LibraryKeyboard.SPACE -> 3f
    LibraryKeyboard.DONE -> 2f
    LibraryKeyboard.BACKSPACE, LibraryKeyboard.CLEAR, LibraryKeyboard.SHIFT, LibraryKeyboard.SYMBOLS -> 1.6f
    else -> 1f
}

// ---- work under way ----

/** Work under way ([Ps2Controller.Progress]) as the console shows a copy: the words, and a bar filling under them. */
@Composable
internal fun Ps2ProgressLayer(font: Ps2ComposeFont) {
    val p = Ps2Ui.controller.progress ?: return
    var t by remember { mutableLongStateOf(0L) }
    LaunchedEffect(p) { while (true) { t = System.currentTimeMillis(); delay(33) } }
    Ps2FrameBox { unit, _, _ ->
        var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
        Box(
            Modifier.fillMaxSize().pointerInput(p, unit) {
                detectTapGestures { pt ->
                    if (pt.y / unit > 392f && ps2HintAt(spans, pt.x / unit) == Ps2Button.CIRCLE) Ps2Ui.controller.back()
                }
            },
        ) {
            Canvas(Modifier.fillMaxSize()) {
                drawRect(Color.Black.copy(alpha = 0.7f))
                val lines = p.message.split('\n').flatMap { wrap(font, it, 460f, 0.7f) }
                val top = 196f - lines.size * 13f
                for ((k, line) in lines.withIndex()) ps2TextCentred(font, line, 320f, top + k * 26f, unit, Ps2Colors.Text, 0.7f)
                val by = 214f + lines.size * 13f
                val x0 = 170f; val w = 300f; val h = 10f
                drawRect(Color(0xFF6A6A74), Offset(x0 * unit, by * unit), Size(w * unit, h * unit), style = androidx.compose.ui.graphics.drawscope.Stroke(1.2f * unit))
                val f = p.fraction
                if (f >= 0f) {
                    drawRect(Ps2Colors.Choice, Offset((x0 + 2f) * unit, (by + 2f) * unit), Size((w - 4f) * f.coerceIn(0f, 1f) * unit, (h - 4f) * unit))
                } else {
                    // Length unknown: a block runs along the bar.
                    val k = ((t % 1600L) / 1600f)
                    val bw = 70f
                    val bx = x0 + 2f + (w - 4f - bw) * (if (k < 0.5f) k * 2f else 2f - k * 2f)
                    drawRect(Ps2Colors.Choice, Offset(bx * unit, (by + 2f) * unit), Size(bw * unit, (h - 4f) * unit))
                }
                p.detail?.let { ps2TextCentred(font, it, 320f, by + 18f, unit, Ps2Colors.Dim, fitScale(font, it, 0.55f, 460f)) }
                spans = if (p.onCancel != null) ps2Hints(font, listOf(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.cancel"))), unit) else emptyList()
            }
        }
    }
}

// ---- notices ----

/**
 * Short notes (what the app says in a toast elsewhere), shown over PS2 Mode in its lettering on a
 * dark band above the hints, newest at the bottom, each for a few seconds.
 */
object Ps2Notices {
    class Notice(val text: String, val until: Long)

    val shown = mutableStateListOf<Notice>()

    fun show(text: String, long: Boolean = false) {
        val run = {
            shown += Notice(text, System.currentTimeMillis() + if (long) 4500L else 2600L)
            while (shown.size > 3) shown.removeAt(0)
        }
        if (android.os.Looper.myLooper() == android.os.Looper.getMainLooper()) run()
        else android.os.Handler(android.os.Looper.getMainLooper()).post(run)
    }
}

/** PS2 Mode's screens are showing: the app's prompts and notes go to its dialog and notices. */
fun ps2Showing(): Boolean = Ps2Mode.active.value && Ps2Ui.drawing.intValue > 0

/** Say [text] the way the screen showing says things: PS2 Mode's notices, else a toast. */
fun ps2Toast(context: android.content.Context, text: String, long: Boolean = false) {
    if (ps2Showing()) Ps2Notices.show(text, long)
    else android.widget.Toast.makeText(context, text, if (long) android.widget.Toast.LENGTH_LONG else android.widget.Toast.LENGTH_SHORT).show()
}

@Composable
internal fun Ps2NoticeLayer(font: Ps2ComposeFont) {
    val list = Ps2Notices.shown
    if (list.isEmpty()) return
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(list.size) {
        while (list.isNotEmpty()) {
            now = System.currentTimeMillis()
            list.removeAll { it.until < now }
            delay(100)
        }
    }
    Ps2FrameBox { unit, _, _ ->
        Canvas(Modifier.fillMaxSize()) {
            var y = 352f
            for (n in list.reversed()) {
                val left = n.until - now
                val a = (left / 300f).coerceIn(0f, 1f)
                val lines = wrap(font, n.text, 500f, 0.6f).take(3)
                val h = lines.size * 22f + 10f
                y -= h
                drawRect(Color.Black.copy(alpha = 0.7f * a), Offset(60f * unit, y * unit), Size(520f * unit, h * unit))
                for ((k, l) in lines.withIndex()) ps2TextCentred(font, l, 320f, y + 2f + k * 22f, unit, Ps2Colors.Text, 0.6f, a)
                y -= 6f
            }
        }
    }
}

// ---- the app's prompts, in the console's dialog ----

/**
 * A yes/no prompt the app raises ([com.armsx2.ui.common.ConfirmOverlay]) shown as the console's
 * dialog while PS2 Mode's screens are up. It stays while the caller keeps it composed; answering
 * it runs [onYes] or [onNo], as the app's own prompt would.
 */
@Composable
fun Ps2Confirm(key: String, title: String, message: String, yes: String, no: String, onYes: () -> Unit, onNo: () -> Unit) {
    val y by rememberUpdatedState(onYes)
    val n by rememberUpdatedState(onNo)
    val c = Ps2Ui.controller
    DisposableEffect(key, title, message, yes, no) {
        val text = listOf(title, message).filter { it.isNotBlank() }.joinToString("\n")
        Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
        val d = Ps2Controller.Dialog(text, listOf(Ps2Option(yes) { y() }, Ps2Option(no) { n() }), focus = 1, onDismiss = { n() })
        c.dialog = d
        onDispose { if (c.dialog === d) c.dialog = null }
    }
}

/**
 * A choice among a few answers ([com.armsx2.ui.common.ChoiceOverlay], or PS2 Mode's own screens) as
 * the console's dialog, its buttons in the order given; Circle is [onDismiss].
 */
@Composable
fun Ps2Choose(key: String, title: String, message: String, choices: List<Pair<String, () -> Unit>>, focus: Int, onDismiss: () -> Unit) {
    val picks by rememberUpdatedState(choices)
    val dismiss by rememberUpdatedState(onDismiss)
    val c = Ps2Ui.controller
    DisposableEffect(key, title, message, choices.map { it.first }) {
        val text = listOf(title, message).filter { it.isNotBlank() }.joinToString("\n")
        Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
        val buttons = picks.indices.map { i -> Ps2Option(picks[i].first) { picks.getOrNull(i)?.second?.invoke() } }
        val d = Ps2Controller.Dialog(text, buttons, focus = focus.coerceIn(0, (buttons.size - 1).coerceAtLeast(0)), onDismiss = { dismiss() })
        c.dialog = d
        onDispose { if (c.dialog === d) c.dialog = null }
    }
}

/** A notice the app raises ([com.armsx2.ui.common.NotifyOverlay]) as the console's dialog with one OK. */
@Composable
fun Ps2Notify(key: String, title: String, message: String, ok: String, onOk: () -> Unit) {
    val k by rememberUpdatedState(onOk)
    val c = Ps2Ui.controller
    DisposableEffect(key, title, message, ok) {
        val text = listOf(title, message).filter { it.isNotBlank() }.joinToString("\n")
        Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
        val d = Ps2Controller.Dialog(text, listOf(Ps2Option(ok) { k() }), focus = 0, onDismiss = { k() })
        c.dialog = d
        onDispose { if (c.dialog === d) c.dialog = null }
    }
}

/**
 * A list to choose one item from, opened as one of PS2 Mode's lists of rows while this is composed
 * (the app's own pickers, in PS2 Mode); the chosen item reads "in use". Closing the list without a
 * choice is [onDismiss]; the caller ends the picker by no longer composing it.
 */
@Composable
fun Ps2PickList(key: String, title: String, items: List<Pair<String, Boolean>>, onPick: (Int) -> Unit, onDismiss: () -> Unit) {
    val c = Ps2Ui.controller
    val pick by rememberUpdatedState(onPick)
    val dismiss by rememberUpdatedState(onDismiss)
    val active = I18n.get("backend.driver.active")
    DisposableEffect(key) {
        val picked = booleanArrayOf(false)
        val folder = Ps2Node.Folder("pick.$key", title, layout = Ps2Layout.ROWS, onClose = { if (!picked[0]) dismiss() }) {
            items.mapIndexed { i, (name, on) ->
                Ps2Node.Action("pick.$key.$i", name, sub = if (on) active else null) {
                    picked[0] = true
                    pick(i)
                }
            }
        }
        c.open(folder)
        onDispose {
            picked[0] = true
            val at = c.levels.indexOfFirst { it.node === folder }
            if (at >= 0) c.closeTo(at)
        }
    }
}
