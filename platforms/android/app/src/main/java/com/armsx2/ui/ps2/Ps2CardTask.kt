package com.armsx2.ui.ps2

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.armsx2.i18n.I18n
import com.armsx2.memcard.MemcardCovers
import com.armsx2.memcard.Ps2MemoryCard
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Copy, Delete or Format in the Browser, asked and shown in place as the BIOS does it (laid out from
 * its own screens): a copy's destination, then "Are you sure?" (and, when the destination has the save
 * already, whether to write over it), then the change with a line at the foot of the screen saying what
 * is happening, then how it went. While one is up it takes the pad ([Ps2Controller.cardTask]).
 */
internal class Ps2CardTask(
    val kind: Kind,
    /** The card the save is on (Copy, Delete), or the card to format. */
    val card: Ps2Art.Card,
    /** The page it is asked on; the pad waits while another is showing (the card still flying in). */
    val pageKey: String,
    /** The save copied or deleted. */
    val save: MemcardCovers.SaveRef? = null,
    /** Where a copy goes. */
    val target: Ps2Art.Card? = null,
    /** A copy's destination has the save already: asked after Yes, whether to write over it. */
    private val exists: () -> Boolean = { false },
    /** The change itself, off the main thread; true has a copy write over the save there. */
    private val work: (overwrite: Boolean) -> Ps2Saves.Result,
    /** After it: null when it was turned down, else how it went, once Circle closes it. */
    private val onFinished: (Ps2Saves.Result?) -> Unit = {},
) {
    enum class Kind { COPY, DELETE, FORMAT }
    enum class Step { DESTINATION, ASK, OVERWRITE, WORKING, DONE }

    var step by mutableStateOf(if (kind == Kind.COPY) Step.DESTINATION else Step.ASK)
        private set

    /** The cursor on Yes: the BIOS starts it there for a copy, on No for Delete, Format and writing over a save. */
    var yes by mutableStateOf(kind == Kind.COPY)
        private set

    /** When the change started, and when it was over ([System.nanoTime]); 0 before. */
    var startedAt = 0L
        private set
    var endedAt by mutableLongStateOf(0L)
        private set
    var result by mutableStateOf<Ps2Saves.Result?>(null)
        private set

    val succeeded: Boolean get() = result == Ps2Saves.Result.OK

    /** Frames since the change started, and since it was over, at the console's rate. */
    fun workFrames(now: Long): Float = if (startedAt == 0L) 0f else (now - startedAt) / 1e9f * FPS
    fun doneFrames(now: Long): Float = if (endedAt == 0L) 0f else (now - endedAt) / 1e9f * FPS

    /** How it went is on the screen (a copy's icon has stood up first): Circle closes it. */
    fun settled(now: Long): Boolean =
        step == Step.DONE && doneFrames(now) >= (if (kind == Kind.COPY && succeeded) STAND_FRAMES else 0f)

    private fun showing(c: Ps2Controller) = c.levels.lastOrNull()?.node?.key == pageKey && Ps2Ui.cardOpening == 0L

    fun move(c: Ps2Controller, dx: Int) {
        if (!showing(c) || (step != Step.ASK && step != Step.OVERWRITE)) return
        val want = when {
            dx < 0 -> true
            dx > 0 -> false
            else -> return
        }
        if (want == yes) return
        yes = want
        Ps2Sounds.sideways = true
        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
    }

    /** Cross on Yes or No (or on a copy's destination); nothing while the change runs or after it. */
    fun confirm(c: Ps2Controller) {
        if (!showing(c)) return
        when (step) {
            Step.DESTINATION -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                step = Step.ASK
                yes = true
            }
            Step.ASK -> when {
                !yes -> cancel(c)
                kind == Kind.COPY && exists() -> {
                    Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                    step = Step.OVERWRITE
                    yes = false
                }
                else -> start(overwrite = false)
            }
            Step.OVERWRITE -> if (yes) start(overwrite = true) else cancel(c)
            Step.WORKING, Step.DONE -> {}
        }
    }

    /** Circle: turned down before the change, closed once how it went is showing, nothing while it runs. */
    fun back(c: Ps2Controller) {
        if (!showing(c)) return
        when (step) {
            Step.DESTINATION, Step.ASK, Step.OVERWRITE -> cancel(c)
            Step.WORKING -> {}
            Step.DONE -> if (settled(System.nanoTime())) {
                c.cardTask = null
                Ps2Sounds.play(Ps2Sounds.Sfx.CANCEL)
                onFinished(result)
            }
        }
    }

    private fun cancel(c: Ps2Controller) {
        c.cardTask = null
        Ps2Sounds.play(Ps2Sounds.Sfx.CANCEL)
        onFinished(null)
    }

    private fun start(overwrite: Boolean) {
        Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
        step = Step.WORKING
        startedAt = System.nanoTime()
        CoroutineScope(Dispatchers.Main).launch {
            val r = withContext(Dispatchers.IO) { runCatching { work(overwrite) }.getOrDefault(Ps2Saves.Result.FAILED) }
            // At the BIOS's own pace: its pictures take their time even when the change is quicker.
            val least = (minWorkFrames / FPS * 1000f).toLong()
            val spent = (System.nanoTime() - startedAt) / 1_000_000L
            if (spent < least) delay(least - spent)
            result = r
            endedAt = System.nanoTime()
            step = Step.DONE
            if (r != Ps2Saves.Result.OK) Ps2Sounds.play(Ps2Sounds.Sfx.ERROR)
        }
    }

    /** How long the BIOS shows each at least, in frames (from its own screens). */
    private val minWorkFrames: Float
        get() = when (kind) {
            Kind.COPY -> 110f
            Kind.DELETE -> 90f
            Kind.FORMAT -> 150f
        }

    /** The line at the foot of the save page for where it is, or null. */
    fun footLine(now: Long): String? = when (step) {
        Step.DESTINATION -> I18n.get("ps2.copyWhere")
        Step.OVERWRITE -> I18n.get("ps2.overwriteAsk")
        Step.ASK -> null
        Step.WORKING -> when (kind) {
            Kind.COPY -> I18n.get("ps2.copyingNow")
            Kind.DELETE -> I18n.get("ps2.deletingNow")
            Kind.FORMAT -> null
        }
        Step.DONE -> when {
            // A copy's icon is still standing up: the copy is not done until it stands.
            !settled(now) -> if (kind == Kind.COPY) I18n.get("ps2.copyingNow") else null
            !succeeded -> failure()
            kind == Kind.COPY -> I18n.get("ps2.copyDone")
            kind == Kind.DELETE -> I18n.get("ps2.deleteDone")
            else -> null
        }
    }

    /** What went wrong, in words, or null when it went through. */
    fun failure(): String? = when (result) {
        null, Ps2Saves.Result.OK -> null
        Ps2Saves.Result.NO_SPACE -> I18n.get("ps2.noSpace").format(ps2CardName((target ?: card).slot))
        Ps2Saves.Result.EXISTS -> I18n.get("ps2.exists").format(ps2CardName((target ?: card).slot))
        Ps2Saves.Result.UNFORMATTED -> I18n.get("ps2.unformatted").format(ps2CardName((target ?: card).slot))
        Ps2Saves.Result.UNSUPPORTED -> I18n.get("ps2.cardUnsupported")
        Ps2Saves.Result.PROTECTED -> I18n.get("ps2.copyProtected")
        Ps2Saves.Result.FAILED -> I18n.get("ps2.saveFailed")
    }

    /** The pad hints for where it is: none while the change runs, Back once it is over. */
    fun hints(now: Long): List<Ps2Hint> = when (step) {
        Step.WORKING -> emptyList()
        Step.DONE -> if (settled(now)) listOf(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back"))) else emptyList()
        else -> listOf(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")), Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
    }

    companion object {
        const val FPS = 59.94f

        /** A copy's icon standing up once the data is written, in frames. */
        const val STAND_FRAMES = 40f
    }
}

// ---- a save's page ----

/** The save page's column, in frame pixels, as the BIOS sets it. */
private const val SAVE_CX = 432f
private const val OPTION_TOP = 236f
private const val OPTION_PITCH = 44f
private const val OPTION_SCALE = 0.85f

/** Where a copy or delete puts its word, Are you sure? and Yes / No. */
private const val ACTION_TOP = 212f
private const val SURE_TOP = 263f
private const val YES_NO_TOP = 303f

/** The icon's box at rest, and with a copy under way the two boxes it and its copy stand in. */
private val ICON_REST = floatArrayOf(56f, 67f, 170f, 236f)
private val ICON_RAISED = floatArrayOf(92f, 18f, 119f, 165f)
private val ICON_COPY = floatArrayOf(92f, 164f, 119f, 165f)

/**
 * A save on a card as the BIOS's Browser shows it: its icon at the left, and at the right the card it
 * is on, its name in yellow on the lines its icon.sys splits it into, when it was written and its size,
 * then Copy and Delete, both asked and done right here ([Ps2CardTask]). A copy raises the icon and
 * brings its copy in under it, flat at first, standing up once it is written; a deleted save's icon
 * shrinks away to the floor.
 */
@Composable
internal fun Ps2SavePageView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder) {
    val c = Ps2Ui.controller
    val save = folder.art as? Ps2Art.Save ?: return
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val sys = rememberPs2IconSys(save)
    val changes = Ps2Saves.changes.intValue
    // Kept as last read once the save is gone (deleted), as the BIOS keeps its size on the page.
    val info by produceState<Ps2MemoryCard.SaveInfo?>(null, save.ref.card.path, save.ref.folder, changes) {
        value = withContext(Dispatchers.IO) { Ps2MemoryCard.saveInfo(save.ref.card, save.ref.folder) } ?: value
    }
    val task = c.cardTask?.takeIf { it.pageKey == folder.key }
    val targetFree by produceState<Long?>(null, task?.target?.file?.path, changes) {
        value = task?.target?.file?.let { f -> withContext(Dispatchers.IO) { Ps2MemoryCard.freeKb(f) } }
    }
    var now by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(task) { if (task != null) while (true) withFrameMillis { now = System.nanoTime() } }
    val raised by animateFloatAsState(if (task?.kind == Ps2CardTask.Kind.COPY) 1f else 0f, tween(300), label = "saveIconRaised")
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val rows = rememberUpdatedState(items.size to focus)
    Box(
        Modifier.fillMaxSize().pointerInput(folder.key, unit) {
            detectTapGestures { p ->
                val fx = p.x / unit
                val fy = p.y / unit
                if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                val t = c.cardTask?.takeIf { it.pageKey == folder.key }
                if (t != null) {
                    when (t.step) {
                        Ps2CardTask.Step.DESTINATION -> if (fx > 300f && fy in 270f..340f) c.confirm()
                        Ps2CardTask.Step.ASK, Ps2CardTask.Step.OVERWRITE -> if (fx > 300f && fy in YES_NO_TOP - 8f..YES_NO_TOP + 34f) {
                            val wantYes = fx < SAVE_CX
                            if (t.yes != wantYes) c.move(if (wantYes) -1 else 1, 0)
                            c.confirm()
                        }
                        else -> {}
                    }
                    return@detectTapGestures
                }
                val (count, f) = rows.value
                val ty = fy - TAP_DROP - OPTION_TOP
                if (fx < 300f || ty < 0f) return@detectTapGestures
                val i = (ty / OPTION_PITCH).toInt()
                if (i !in 0 until count) return@detectTapGestures
                if (i == f) c.confirm() else c.setFocus(i)
            }
        },
    ) {
        val margin = LocalPs2Margin.current
        val vmargin = LocalPs2VMargin.current
        val backdrop = if (ps2IconBackdrops()) rememberPs2Backdrop(folder.art) else null
        val lit by animateFloatAsState(if (backdrop != null) 1f else 0f, tween(400), label = "saveBackdrop")
        val colour by rememberPs2RoomColor(folder.art)
        Canvas(Modifier.fillMaxSize()) {
            browserRoom(unit, tint = detailShade(colour), margin = margin, colour = colour, vmargin = vmargin)
            if (backdrop != null && lit > 0f) ps2Backdrop(backdrop, unit, margin, lit, vmargin)
            ps2TopBar(font, unit)
            val cx = SAVE_CX
            folder.subtitle?.let { ps2TextCentred(font, it, cx, 77f, unit, Ps2Colors.Dim, fitScale(font, it, 0.6f, 300f)) }
            val lines = sys?.titleLines?.takeIf { it.isNotEmpty() }?.take(2) ?: wrap(font, folder.title, 300f, 0.72f).take(2)
            for ((k, line) in lines.withIndex()) ps2TextCentred(font, line, cx, 106f + 28f * k, unit, Ps2Colors.Title, fitScale(font, line, 0.72f, 300f))
            ps2TextCentred(font, Ps2Clock.infoStamp(save.ref.modified), cx, 167f, unit, Ps2Colors.Text, 0.6f)
            info?.let { ps2TextCentred(font, I18n.get("ps2.info.kb").format(String.format(java.util.Locale.US, "%,d", it.sizeKb)), cx, 187f, unit, Ps2Colors.Text, 0.6f) }
            when {
                task == null -> for ((k, node) in items.withIndex()) {
                    val col = if (k == focus) Ps2Colors.Selected else Ps2Colors.Unselected
                    ps2TextCentred(font, node.title, cx, OPTION_TOP + k * OPTION_PITCH, unit, col, fitScale(font, node.title, OPTION_SCALE, 280f))
                }
                task.kind == Ps2CardTask.Kind.COPY -> copyLines(font, task, cx, unit, targetFree)
                task.kind == Ps2CardTask.Kind.DELETE -> {
                    ps2TextCentred(font, I18n.get("action.delete"), cx, ACTION_TOP, unit, Ps2Colors.Title, OPTION_SCALE)
                    askLines(font, task, cx, unit)
                }
            }
            task?.footLine(now)?.let { footLine(font, it, unit, now) }
            spans = ps2Hints(
                font,
                task?.hints(now) ?: buildList {
                    add(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")))
                    add(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
                    if (ps2HasOptions(items.getOrNull(focus))) add(Ps2Hint(Ps2Button.TRIANGLE, ps2OptionsLabel(items.getOrNull(focus))))
                },
                unit,
            )
        }
        // The icon: shrinking away to the floor as it is deleted (about a point under it, as the BIOS's
        // goes), raised while a copy is made.
        val deleting = task?.takeIf { it.kind == Ps2CardTask.Kind.DELETE && (it.step == Ps2CardTask.Step.WORKING || it.step == Ps2CardTask.Step.DONE) }
        val shrink = when {
            deleting == null -> 1f
            deleting.step == Ps2CardTask.Step.DONE && deleting.succeeded -> 0f
            deleting.step == Ps2CardTask.Step.DONE -> 1f
            else -> (1f - (deleting.workFrames(now) - 44f) / 38f).coerceIn(0f, 1f)
        }
        if (shrink > 0f) {
            val box = lerpBox(ICON_REST, ICON_RAISED, raised)
            Ps2SaveRefIcon(
                save, true,
                Modifier.offset(box[0].framePx(unit), box[1].framePx(unit)).size(box[2].framePx(unit), box[3].framePx(unit))
                    .graphicsLayer { scaleX = shrink; scaleY = shrink; transformOrigin = TransformOrigin(0.62f, 1.11f) },
                maxWidth = 400,
            )
        }
        // The copy, under it: flat while it is written, standing up once it is.
        val copy = task?.takeIf { it.kind == Ps2CardTask.Kind.COPY }
        val stand = when {
            copy == null -> 0f
            copy.step == Ps2CardTask.Step.WORKING -> 0.55f
            copy.step == Ps2CardTask.Step.DONE && copy.succeeded -> min(1f, 0.55f + 0.45f * copy.doneFrames(now) / Ps2CardTask.STAND_FRAMES)
            else -> 0f
        }
        if (stand > 0f) {
            Ps2SaveRefIcon(
                save, true,
                Modifier.offset(ICON_COPY[0].framePx(unit), ICON_COPY[1].framePx(unit)).size(ICON_COPY[2].framePx(unit), ICON_COPY[3].framePx(unit))
                    .graphicsLayer { scaleY = stand; transformOrigin = TransformOrigin(0.5f, 1.145f) },
                maxWidth = 400,
            )
        }
    }
}

private fun lerpBox(a: FloatArray, b: FloatArray, t: Float) = FloatArray(4) { a[it] + (b[it] - a[it]) * t }

/** Copy's lines: its destination (the card in the other slot, with its free space), then the question. */
private fun DrawScope.copyLines(font: Ps2ComposeFont, task: Ps2CardTask, cx: Float, unit: Float, targetFree: Long?) {
    val name = ps2CardName((task.target ?: task.card).slot)
    val copyWord = I18n.get("ps2.copy")
    if (task.step == Ps2CardTask.Step.DESTINATION) {
        ps2TextCentred(font, copyWord, cx, ACTION_TOP, unit, Ps2Colors.Title, OPTION_SCALE)
        arrowDown(cx, 252f, unit, Ps2Colors.Title)
        ps2TextCentred(font, name, cx, 285f, unit, Ps2Colors.Selected, 0.6f)
        // The arrows either side, as the BIOS sets them by the cards it can copy to.
        val half = font.width(name, 0.6f) / 2f
        sideArrow(cx - half - 16f, 299f, left = true, unit = unit)
        sideArrow(cx + half + 16f, 299f, left = false, unit = unit)
        targetFree?.let { kb ->
            val free = I18n.get("ps2.freeSpace").format(String.format(java.util.Locale.US, "%,d", kb))
            ps2TextCentred(font, free, cx, 310f, unit, Ps2Colors.Dim, 0.5f)
        }
        return
    }
    // "Copy -> Memory Card (PS2)/2" on one line: Copy large, the card small, sharing their foot.
    val wc = font.width(copyWord, OPTION_SCALE)
    val wn = font.width(name, 0.6f)
    val gap = 28f
    val left = cx - (wc + gap + wn) / 2f
    ps2Text(font, copyWord, left, ACTION_TOP, unit, Ps2Colors.Title, OPTION_SCALE)
    arrowRight(left + wc + gap / 2f, ACTION_TOP + 20f, unit, Ps2Colors.Title)
    ps2Text(font, name, left + wc + gap, ACTION_TOP + 30.4f * (OPTION_SCALE - 0.6f), unit, Ps2Colors.Title, 0.6f)
    askLines(font, task, cx, unit)
}

/** "Are you sure?" over Yes and No; faded once the answer is given and the change is under way. */
private fun DrawScope.askLines(font: Ps2ComposeFont, task: Ps2CardTask, cx: Float, unit: Float) {
    val asking = task.step == Ps2CardTask.Step.ASK || task.step == Ps2CardTask.Step.OVERWRITE
    val alpha = if (asking) 1f else 0.3f
    ps2TextCentred(font, I18n.get("ps2.areYouSure"), cx, SURE_TOP, unit, Ps2Colors.Text, 0.75f, alpha)
    ps2TextCentred(font, I18n.get("action.yes"), cx - 42f, YES_NO_TOP, unit, if (task.yes) Ps2Colors.Selected else Ps2Colors.Unselected, 0.75f, alpha)
    ps2TextCentred(font, I18n.get("action.no"), cx + 42f, YES_NO_TOP, unit, if (!task.yes) Ps2Colors.Selected else Ps2Colors.Unselected, 0.75f, alpha)
}

/** The line at the foot of the screen, coming and going a beat every 69 frames as the BIOS's does. */
private fun DrawScope.footLine(font: Ps2ComposeFont, text: String, unit: Float, now: Long) {
    val f = now / 1e9f * Ps2CardTask.FPS
    val alpha = 0.2f + 0.8f * (0.5f + 0.5f * cos(f / 69f * 2f * PI.toFloat()))
    ps2TextCentred(font, text, 320f, 353f, unit, Ps2Colors.Text, fitScale(font, text, 0.75f, 560f), alpha)
}

private fun DrawScope.arrowDown(cx: Float, top: Float, unit: Float, colour: Color) {
    drawRect(colour, Offset((cx - 2f) * unit, top * unit), androidx.compose.ui.geometry.Size(4f * unit, 12f * unit))
    drawPath(Path().apply {
        moveTo((cx - 7f) * unit, (top + 11f) * unit); lineTo((cx + 7f) * unit, (top + 11f) * unit); lineTo(cx * unit, (top + 20f) * unit); close()
    }, colour)
}

private fun DrawScope.arrowRight(cx: Float, cy: Float, unit: Float, colour: Color) {
    drawRect(colour, Offset((cx - 9f) * unit, (cy - 1.5f) * unit), androidx.compose.ui.geometry.Size(9f * unit, 3f * unit))
    drawPath(Path().apply {
        moveTo(cx * unit, (cy - 5f) * unit); lineTo((cx + 7f) * unit, cy * unit); lineTo(cx * unit, (cy + 5f) * unit); close()
    }, colour)
}

private fun DrawScope.sideArrow(x: Float, cy: Float, left: Boolean, unit: Float) {
    val tip = if (left) x - 5f else x + 5f
    val base = if (left) x + 4f else x - 4f
    drawPath(Path().apply {
        moveTo(base * unit, (cy - 6f) * unit); lineTo(tip * unit, cy * unit); lineTo(base * unit, (cy + 6f) * unit); close()
    }, Ps2Colors.Text)
}

// ---- formatting a card ----

/** Format now?'s Yes and No: their row, and how far each sits from the middle of the screen. */
internal const val FORMAT_YES_NO_TOP = 254f
internal const val FORMAT_CHOICE_DX = 42f

/**
 * A card with no file system, as the BIOS takes it when it opens one: "Unformatted. Format now?" with
 * Yes and No (No first), then "Formatting... Do not remove memory card.", then "Formatting completed."
 * under the Browser's orb. Drawn over the card's page.
 */
internal fun DrawScope.formatLines(font: Ps2ComposeFont, task: Ps2CardTask, unit: Float, now: Long, glow: ImageBitmap?) {
    val cx = 320f
    when (task.step) {
        Ps2CardTask.Step.ASK, Ps2CardTask.Step.OVERWRITE, Ps2CardTask.Step.DESTINATION -> {
            ps2TextCentred(font, I18n.get("ps2.unformattedNow"), cx, 176f, unit, Ps2Colors.Text, 0.8f)
            ps2TextCentred(font, I18n.get("ps2.formatNow"), cx, 209f, unit, Ps2Colors.Text, 0.8f)
            val yesX = cx - FORMAT_CHOICE_DX
            val noX = cx + FORMAT_CHOICE_DX
            orb(glow, if (task.yes) yesX else noX, 271f, 58f, unit)
            ps2TextCentred(font, I18n.get("action.yes"), yesX, FORMAT_YES_NO_TOP, unit, if (task.yes) Ps2Colors.Choice else Ps2Colors.Unselected, 0.8f)
            ps2TextCentred(font, I18n.get("action.no"), noX, FORMAT_YES_NO_TOP, unit, if (!task.yes) Ps2Colors.Choice else Ps2Colors.Unselected, 0.8f)
        }
        Ps2CardTask.Step.WORKING -> {
            ps2TextCentred(font, I18n.get("ps2.formattingNow"), cx, 206f, unit, Ps2Colors.Text, 0.8f)
            val keep = I18n.get("ps2.keepCardIn")
            ps2TextCentred(font, keep, cx, 240f, unit, Ps2Colors.Text, fitScale(font, keep, 0.8f, 560f))
        }
        Ps2CardTask.Step.DONE -> {
            val failed = task.failure()
            if (failed != null) {
                for ((k, line) in wrap(font, failed, 480f, 0.7f).take(3).withIndex()) ps2TextCentred(font, line, cx, 196f + 26f * k, unit, Ps2Colors.Text, 0.7f)
            } else {
                orb(glow, cx, 193f, 48f, unit)
                ps2TextCentred(font, I18n.get("ps2.formatDone"), cx, 206f, unit, Ps2Colors.Text, 0.8f)
            }
        }
    }
}

/** The Browser's orb (its soft white light), [size] frame pixels across, centred at ([x], [y]). */
private fun DrawScope.orb(glow: ImageBitmap?, x: Float, y: Float, size: Float, unit: Float) {
    if (glow == null) return
    drawImage(
        glow,
        dstOffset = IntOffset(((x - size / 2f) * unit).roundToInt(), ((y - size / 2f) * unit).roundToInt()),
        dstSize = IntSize((size * unit).roundToInt(), (size * unit).roundToInt()),
        colorFilter = ColorFilter.tint(Color(118f / 128f, 118f / 128f, 118f / 128f), BlendMode.Modulate),
        blendMode = BlendMode.Plus,
    )
}

// ---- Version Information ----

/** Where the BIOS's Version Information sets its rows: names ending at 431, values from 456. */
private const val VERSION_TOP = 220f
private const val VERSION_PITCH = 22.4f

/**
 * Version Information as the BIOS shows it, beside the main menu's orbs: its title in yellow and a
 * row for each part, the name right-aligned and its version after it, the chosen name lit. ARMSX2's
 * own parts in its rows (the BIOS's show its Browser, CD Player and PlayStation Driver).
 */
@Composable
internal fun Ps2VersionView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level, folder: Ps2Node.Folder) {
    val c = Ps2Ui.controller
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val count = rememberUpdatedState(items.size)
    Box(
        Modifier.fillMaxSize().pointerInput(folder.key, unit) {
            detectTapGestures { p ->
                val fx = p.x / unit
                val fy = p.y / unit
                if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                val ty = fy - TAP_DROP - VERSION_TOP + 6f
                if (fx < 300f || ty < 0f) return@detectTapGestures
                val i = (ty / VERSION_PITCH).toInt()
                if (i !in 0 until count.value) return@detectTapGestures
                if (i == c.levels.lastOrNull()?.focus) c.confirm() else c.setFocus(i)
            }
        },
    ) {
        Canvas(Modifier.fillMaxSize()) {
            ps2TextCentred(font, folder.title, 443f, 153f, unit, Ps2Colors.Title, fitScale(font, folder.title, 0.8f, 300f))
            for ((k, node) in items.withIndex()) {
                val y = VERSION_TOP + k * VERSION_PITCH
                ps2TextRight(font, node.title, 431f, y, unit, if (k == focus) Ps2Colors.Selected else Ps2Colors.Dim, fitScale(font, node.title, 0.6f, 130f))
                node.subtitle?.takeIf { it.isNotBlank() }?.let { ps2Text(font, it, 456f, y, unit, Ps2Colors.Text, fitScale(font, it, 0.6f, 618f - 456f)) }
            }
            spans = ps2Hints(
                font,
                buildList {
                    if (items.getOrNull(focus)?.key == VERSION_ABOUT) add(Ps2Hint(Ps2Button.CROSS, I18n.get("ps2.enter")))
                    add(Ps2Hint(Ps2Button.CIRCLE, I18n.get("action.back")))
                },
                unit,
            )
        }
    }
}

/** The Version Information row that opens About (the others only say what they are). */
internal const val VERSION_ABOUT = "version.about"
