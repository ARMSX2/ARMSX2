package com.armsx2.ui.ps2

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.requiredHeight
import androidx.compose.foundation.layout.requiredWidth
import androidx.compose.foundation.layout.wrapContentSize
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.unit.dp
import kotlin.math.roundToInt

/**
 * Settings screens as PS2 Mode lists.
 *
 * A settings tab is composed out of sight with [LocalPs2Collector] set, and each of its rows
 * (ToggleRow, IntSliderRow, SegmentedRow, SegmentedGridRow, the CollapsibleSections they sit in,
 * and every named button) then hands PS2 Mode a node in place of drawing itself. So the tab's own
 * code still decides what is shown, what each setting is set to and how a change is saved, per game
 * or for all, exactly as on the settings screen; PS2 Mode only draws it. Rows come out in the tab's
 * order: each also lays out a line one pixel high, and where that line falls down the hidden tab is
 * its place in the list.
 */
val LocalPs2Collector = staticCompositionLocalOf<Ps2Collector?> { null }

class Ps2Collector(
    /** On and Off as PS2 Mode words them. */
    val on: String,
    val off: String,
) {
    private class Entry(val node: Ps2Node, val y: Float, val order: Long)

    private val entries = mutableStateMapOf<Any, Entry>()
    private var next = 0L

    fun put(id: Any, node: Ps2Node) {
        val old = entries[id]
        entries[id] = Entry(node, old?.y ?: Float.MAX_VALUE, old?.order ?: next++)
    }

    fun place(id: Any, y: Float) {
        val old = entries[id] ?: return
        if (old.y != y) entries[id] = Entry(old.node, y, old.order)
    }

    fun remove(id: Any) {
        entries.remove(id)
    }

    /** A collector for a section inside this one. */
    fun child() = Ps2Collector(on, off)

    /**
     * The rows in the tab's order; a section with nothing in it is left out. Worked out again only
     * when a row (or a section's rows) changes, since the open lists read this on every redraw.
     */
    private val ordered = derivedStateOf {
        entries.values
            .sortedWith(compareBy<Entry>({ it.y }, { it.order }))
            .map { it.node }
            .filter { it !is Ps2Node.Folder || !it.live || it.children().isNotEmpty() }
    }

    val nodes: List<Ps2Node> get() = ordered.value
}

/** A row of a hidden tab: [node] handed to PS2 Mode in this row's place. */
@Composable
fun Ps2Collected(collector: Ps2Collector, node: Ps2Node) {
    val id = remember { Any() }
    SideEffect { collector.put(id, node) }
    DisposableEffect(collector) { onDispose { collector.remove(id) } }
    Spacer(
        Modifier
            .fillMaxWidth()
            .height(1.dp)
            .onGloballyPositioned { collector.place(id, it.positionInRoot().y) },
    )
}

/** A section of a hidden tab: a list of its own, holding what [content] hands over. */
@Composable
fun Ps2CollectedSection(collector: Ps2Collector, key: String, title: String, sub: String? = null, content: @Composable () -> Unit) {
    val child = remember(collector) { collector.child() }
    Ps2Collected(collector, Ps2Node.Folder(key, title, sub, live = true) { child.nodes })
    CompositionLocalProvider(LocalPs2Collector provides child) {
        Column { content() }
    }
}

/** The step a pad press moves a range of whole numbers: one, or about a fortieth of a wide one. */
fun ps2IntStep(min: Int, max: Int): Float {
    val span = (max - min).coerceAtLeast(1)
    return if (span <= 40) 1f else (span / 40f).roundToInt().coerceAtLeast(1).toFloat()
}

/**
 * Where hidden tabs are composed: off the left of the screen, drawn at no opacity, a fixed width
 * so their rows lay out as on a settings screen, and tall enough for any tab to scroll inside.
 */
@Composable
internal fun Ps2HiddenHost(content: @Composable () -> Unit) {
    Box(Modifier.fillMaxSize().wrapContentSize(Alignment.TopStart, unbounded = true)) {
        Box(
            Modifier
                .offset(x = (-6000).dp)
                .requiredWidth(560.dp)
                .requiredHeight(1200.dp)
                .graphicsLayer { alpha = 0f },
        ) {
            // The tab's file pickers open PS2 Mode's own browser (Ps2PickersFor).
            Ps2PickersFor { Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) { content() } }
        }
    }
}

/**
 * A settings tab as a PS2 Mode list of its own: [content] composed out of sight while the list is
 * open, its rows handed over (see [Ps2Collector]).
 */
@Composable
fun ps2TabFolder(key: String, title: String, sub: String? = null, content: @Composable () -> Unit): Ps2Node {
    val (on, off) = ps2OnOff()
    val collector = remember(key, on, off) { Ps2Collector(on, off) }
    return Ps2Node.Folder(
        key, title, sub, live = true,
        host = { CompositionLocalProvider(LocalPs2Collector provides collector) { content() } },
    ) { collector.nodes }
}
