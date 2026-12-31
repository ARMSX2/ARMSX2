package com.armsx2.ui.settings

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.nativeKeyCode
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerId
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.i18n.str
import kotlin.math.abs
import kotlin.math.roundToInt
import android.view.KeyEvent as AndroidKeyEvent
import androidx.core.content.edit

/**
 * Shared widget primitives for the in-game settings tabs. Style matches
 * InGameOverlay's MenuRow — left-anchored alpha aura on the row bg,
 * white text, transparent borders. Each row is 24dp tall to keep the
 * tab content fitting in the same 75% screen height the Playing-Now
 * tab uses.
 *
 * A row that edits a [com.armsx2.config.Settings] field names it with `field`, the key
 * Settings.toJson uses. That is what tints the row (see [OverrideMarks]): purple where the game
 * database sets it for the game, soft red where it differs from the inherited value or global default. Each also gets a small marker,
 * a diamond for the database and a circle for the player, so it does not rest on colour alone. A row with no
 * `field` (an app preference, a preset, a picker over several fields) is never tinted.
 */

private val focusBlue = Color(0xFF3DA5FF)

val LocalSettingsScrollState = staticCompositionLocalOf<ScrollState?> { null }

/** The resolved CollapsibleSection titles a settings-search jump must open — the destination's
 * section chain from the search index. Set only while search is resolving a jump, empty the rest
 * of the time. Knowing the chain up front is what lets a collapsed section open for the jump
 * without ever composing its rows to discover where the target lives. */
internal val LocalSettingsSearchOpenSections = staticCompositionLocalOf<Set<String>> { emptySet() }

/** The exclusive input layer the surrounding content belongs to — null on a base screen, a
 *  modal's key inside PadModal's host, which is the only thing that ever provides it.
 *
 *  Ambient rather than a parameter on [controllerFocusable] because every shared widget has to
 *  layer correctly the moment it is placed inside a modal, and a per-widget argument is a rule
 *  forty call sites have to remember. Position in the tree is the one spelling of "which layer
 *  am I in" that cannot be got wrong. */
internal val LocalNavLayer = staticCompositionLocalOf<String?> { null }

@Composable
fun settingsScrollState(): ScrollState = LocalSettingsScrollState.current ?: remember { ScrollState(0) }

/** Horizontal background gradient that matches the divider direction. */
@Composable
internal fun rowAura() = Brush.horizontalGradient(
    listOf(MaterialTheme.colorScheme.onSurface.copy(alpha = 0.055f), Color.Transparent),
)

internal object SettingsControllerNav {
    private data class Item(
        val id: String,
        val onConfirm: (() -> Unit)?,
        val onLeft: (() -> Unit)?,
        val onRight: (() -> Unit)?,
        val layer: String? = null,
        val list: ControllerList? = null,
    )

    /** One entry per modal currently claiming input. [restoreId] is the selection that was
     *  live when it opened, so closing it can put the user back where they were. */
    private class Layer(val key: String, val restoreId: String?)

    // Exclusive input layers. Only items registered with the TOP layer participate in nav, so
    // a modal's selection cannot "escape" into the screen still composed behind its scrim.
    //
    // A stack rather than the single slot this started as, for two reasons. Modals nest (the
    // library's exit confirm is raised from inside the overflow panel), and the save-the-
    // previous-value/restore-on-close idiom that a single slot forces is wrong whenever two
    // sibling subtrees dispose in the order Compose happens to pick: the survivor is left
    // holding a layer that is no longer active, so it looks fine and answers nothing.
    //
    // Written only via pushLayer/popLayer: by PadModal, and by the in-game menu's Friends panel.
    // Everything else reads.
    private val layers = mutableStateListOf<Layer>()

    /** The layer that currently owns input; null when the base screen does. */
    val activeLayer: String? get() = layers.lastOrNull()?.key

    // An UNREGISTERED id is in no layer at all. Spelling that out matters: the map
    // lookup yields null for both "not registered" and "registered at the base
    // layer", so the old one-line form answered TRUE for an unknown id whenever no
    // layer was active — which is exactly the case the callers below have to
    // distinguish.
    private fun inActiveLayer(id: String): Boolean {
        val item = registry[id] ?: return false
        return item.layer == activeLayer
    }

    /** Claim [key] as the exclusive input layer and park the outside selection — that row is
     *  un-navigable now, and a ring left lit on it reads as stuck. */
    fun pushLayer(key: String) {
        layers.add(Layer(key, selectedId.value))
        selectedId.value = null
        scrollVelocity.floatValue = 0f
    }

    /** Release [key]. Removed BY KEY, never "drop the top" — see the note on [layers].
     *  Restores the selection the layer interrupted, so closing a row's info panel returns
     *  you to that row rather than to the top of the pane, which reads as a scroll bug and is
     *  really a nav bug. */
    fun popLayer(key: String) {
        val index = layers.indexOfLast { it.key == key }
        if (index < 0) return
        val gone = layers.removeAt(index)
        if (lateFocus?.layer == key) lateFocus = null
        // Only the layer that was actually on top hands the selection back; a layer buried
        // under a still-open modal must not disturb what that modal has focused.
        if (index != layers.size) return
        selectedId.value = gone.restoreId?.takeIf { inActiveLayer(it) }
        scrollVelocity.floatValue = 0f
    }

    // Persistent registry keyed by row id. Each row UPSERTS its latest closures
    // on every composition (via SideEffect in controllerFocusable) and removes
    // itself on dispose. This is the fix for adjust skipping / getting stuck:
    // the old begin/register/end list assumed every row re-registers on every
    // recomposition, but when you change ONE value only that row recomposes —
    // RootTabs (which calls begin/end) does not — so the list kept a STALE
    // closure capturing the old index, and the next press either no-op'd
    // ("stuck") or double-stepped ("skip"). A registry keyed by id always holds
    // the freshest closure regardless of which rows recomposed.
    private val registry = LinkedHashMap<String, Item>()
    // On-screen position (y, x) per id, fed by controllerFocusable's
    // onGloballyPositioned. Nav order follows this (top→bottom, left→right) so it
    // matches what the user sees even when a section appears later than others
    // (e.g. the memcard "New Card" form, which registers after the card list but
    // is drawn above it).
    private val positions = HashMap<String, Pair<Float, Float>>()
    // Measured width per id, for telling which column a control sits in (see [columnScreens]).
    private val widths = HashMap<String, Float>()
    private val selectedId = mutableStateOf<String?>(null)

    /** How many screens laid out in side-by-side columns are up (the texture and patch managers),
     *  counted through [ColumnControllerNav]. While any is up and no modal owns input, Up/Down stay
     *  in the selection's column and Left/Right reach the next column even where nothing sits level
     *  with the selection. A count, so two such screens overlapping in a transition cannot switch
     *  it off for each other. */
    internal var columnScreens = 0

    /** How many of those keep Up/Down in the column even at its end (RetroAchievements: its options
     *  and its game list scroll apart, and stepping off the end of one into the other read as the
     *  pad wandering). Left/Right still cross. */
    internal var strictColumnScreens = 0
    val scrollVelocity = mutableFloatStateOf(0f)

    /** The id of the currently highlighted control (null if none). Screens read
     *  this to react to WHICH control is focused — e.g. the settings hub snaps its
     *  scroll to the very top when a category chip regains focus. */
    fun currentSelectedId(): String? = selectedId.value

    fun setPosition(id: String, x: Float, y: Float, width: Float = 0f) {
        positions[id] = y to x
        widths[id] = width
    }

    private fun orderedIds(): List<String> {
        // Sort by measured y (then x). Items that haven't reported a position YET — an
        // off-screen row before its first layout, or a freshly-shown one — INHERIT the
        // previous registered item's y instead of sinking to Float.MAX_VALUE at the bottom.
        // Registration order (LinkedHashMap) mirrors visual order, so an unmeasured row stays
        // navigable in place. Without this, Down from a measured row skipped every unmeasured
        // neighbour and jumped to the next measured item (e.g. past a long driver list to the
        // next dropdown header). A stable insertion-order tiebreak keeps same-y rows in order.
        var lastY = 0f
        val effY = HashMap<String, Float>(registry.size)
        val idx = HashMap<String, Int>(registry.size)
        var i = 0
        val layerIds = registry.keys.filter { inActiveLayer(it) }
        for (id in layerIds) {
            positions[id]?.first?.let { lastY = it }
            effY[id] = lastY
            idx[id] = i++
        }
        return layerIds.sortedWith(
            compareBy(
                { effY[it] ?: 0f },
                { positions[it]?.second ?: 0f },
                { idx[it] ?: 0 },
            ),
        )
    }

    fun register(
        id: String,
        onConfirm: (() -> Unit)? = null,
        onLeft: (() -> Unit)? = null,
        onRight: (() -> Unit)? = null,
        layer: String? = null,
        list: ControllerList? = null,
    ) {
        // Upsert — replacing an existing key keeps its insertion order (stable
        // visual order) while refreshing the closures to the current value.
        registry[id] = Item(id, onConfirm, onLeft, onRight, layer, list)
        lateFocus?.let { late ->
            when {
                // The pad has moved since, or another modal is on top: that selection stands.
                late.layer != activeLayer || selectedId.value != late.fallback -> lateFocus = null
                id == late.id && layer == late.layer -> {
                    lateFocus = null
                    selectById(id)
                }
            }
        }
    }

    /** A modal's initial focus that had not registered yet when the modal opened, because the
     *  content it belongs to comes a moment later (the Icon Museum's panel, once its icons have
     *  loaded). The modal opens on [fallback] meanwhile, and [id] takes over when it registers,
     *  as long as the selection is still on [fallback]. */
    private class LateFocus(val layer: String?, val id: String, val fallback: String?)
    private var lateFocus: LateFocus? = null

    /** For PadModal: [id], the focus [layer] asked for on open, is not there yet. Select it when
     *  it registers, unless the pad has moved by then. A null [layer] is the base screen's (the
     *  in-game menu reopening on the control it was left on). */
    fun focusWhenRegistered(layer: String?, id: String) {
        lateFocus = LateFocus(layer, id, selectedId.value)
    }

    fun unregister(id: String) {
        registry.remove(id)
        positions.remove(id)
        widths.remove(id)
        // Handing the selection to the first control scrolls the page there. With the pad driving
        // that keeps it somewhere reachable; under touch it only flung the page to the top when a
        // tapped row went away, so the selection is dropped instead.
        if (selectedId.value == id)
            selectedId.value = if (com.armsx2.ui.common.PadInput.active.value) orderedIds().firstOrNull() else null
    }

    fun clearSelection() {
        selectedId.value = null
        scrollVelocity.floatValue = 0f
    }

    /** Highlight + scroll to the row or section header whose id derives from [label] — used by
     *  settings search after its jump has opened the destination's sections. Sliders append a
     *  composition hash, so those are matched by prefix. Returns true only after the destination
     *  control is visibly composed and registered. */
    fun selectByLabel(label: String): Boolean {
        val ids = orderedIds()
        val id = ids.firstOrNull { settingsRowMatchesLabel(it, label) }
            ?: ids.firstOrNull { settingsSectionMatchesLabel(it, label) }
            ?: return false
        selectedId.value = id
        return true
    }

    /** Focus a specific control by id. Returns false when it hasn't registered yet, so a caller
     *  that composes its controls in the same frame can retry.
     *
     *  Exists for modal layers (see ConfirmOverlay): the home screen decides whether the D-pad
     *  belongs to this registry or to the cover grid by asking [hasSelection], so a modal that
     *  merely claims [activeLayer] without also taking a selection would lose its first press to
     *  the grid behind the scrim. */
    fun selectById(id: String): Boolean {
        if (!inActiveLayer(id)) return false
        selectedId.value = id
        return true
    }

    /** Highlight the first item of the active layer, silently. The fallback a modal takes when
     *  it names no initial focus, or names one that never registered — so a modal can only be
     *  left with nothing selected if it contains nothing focusable at all. Silent because this
     *  fires as the modal appears, and a nav click there sounds like a press the user didn't
     *  make. */
    fun selectFirstInLayer(sfx: Boolean = false): Boolean = selectEdgeOfLayer(first = true, sfx = sfx)

    /** Highlight the first item of the active layer whose top is in view between [top] and [bottom]
     *  (root coordinates), else the first item. Stepping into a scrolled pane lands on what is
     *  already on screen: its first row would scroll the page back up to it, losing the place the
     *  pane was left at. */
    fun selectFirstVisibleInLayer(top: Float, bottom: Float, sfx: Boolean = false): Boolean {
        val ids = orderedIds()
        val index = ids.indexOfFirst { id -> positions[id]?.first?.let { it >= top && it < bottom } == true }
        if (index < 0) return selectEdgeOfLayer(first = true, sfx = sfx)
        val changed = selectedId.value != ids[index]
        selectedId.value = ids[index]
        if (changed && sfx) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        return true
    }

    /** True when a registered item in the active layer is currently highlighted —
     *  i.e. the registry "lane" owns D-pad focus (used by the home screen to split
     *  input between the cover grid and the toolbar/recents lane). */
    fun hasSelection(): Boolean =
        selectedId.value?.let { registry.containsKey(it) && inActiveLayer(it) } == true

    /** Highlight the first (or last) item of the ACTIVE LAYER in visual order. Used when a
     *  direction arrives with nothing selected yet — travelling down or right lands on the
     *  first item, up or left on the last, which is what makes the very first press after a
     *  surface appears feel like it entered from the edge you pushed from. */
    private fun selectEdgeOfLayer(first: Boolean, sfx: Boolean = true): Boolean {
        val ids = orderedIds()
        if (ids.isEmpty()) return false
        val next = if (first) 0 else ids.lastIndex
        val changed = selectedId.value != ids[next]
        selectedId.value = ids[next]
        registry[ids[next]]?.list?.enter(fromBelow = !first)
        if (changed && sfx) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        return true
    }

    /** 2D spatial navigation over the captured on-screen positions: move to the nearest
     *  focusable in the (dx, dy) direction. Rows of side-by-side controls need this — a flat
     *  1D step makes a two-button row feel stuck on its first button, because every direction
     *  just walks the list. Vertical steps exactly one row and then lands on the item in that
     *  row nearest the current x; horizontal takes the nearest item in that direction on
     *  (roughly) the same row. Confined to the active layer. positions[id] = (y, x). */
    fun moveSpatial(dx: Int, dy: Int): Boolean {
        if (dx == 0 && dy == 0) return false
        val curId = selectedId.value
        if (dy != 0 && curId != null && inActiveLayer(curId) && registry[curId]?.list?.step(dy) == true) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
            return true
        }
        val cur = curId?.let { positions[it] }
        if (cur == null) return selectEdgeOfLayer(first = dx > 0 || dy > 0)
        val cy = cur.first
        val cx = cur.second
        val rowTol = 28f // px; items within this |dy| count as the same visual row

        // Candidates come from orderedIds(), NOT from the raw positions map. Two things
        // ride on that. It confines the move to the ACTIVE LAYER — this function used to
        // scan every measured item on screen, so a modal's selection could step straight
        // out through its own scrim onto a row behind it, defeating the one mechanism
        // built to prevent that. And it makes the scan deterministic: positions is a
        // HashMap, so the old iteration order was arbitrary, and any tie between two
        // equally-good candidates was settled differently from run to run.
        val all = orderedIds().mapNotNull { id ->
            if (id == curId) null else positions[id]?.let { id to it }
        }
        val columns = columnScreens > 0 && activeLayer == null
        // In a column layout, Up/Down look in the selection's own column first: the controls whose
        // width overlaps its width. Only when that column has nothing more that way do they look
        // everywhere, as before, so a column's end is never a dead end; on a strict screen it is.
        val curWidth = curId?.let { widths[it] } ?: 0f
        val inColumn = { id: String, p: Pair<Float, Float> ->
            val w = widths[id] ?: 0f
            p.second < cx + curWidth && cx < p.second + w
        }
        val strict = columns && strictColumnScreens > 0 && dy != 0
        val target = (if (columns && dy != 0) spatialTarget(dx, dy, cy, cx, rowTol, all.filter { (id, p) -> inColumn(id, p) }) else null)
            ?: (if (strict) null else spatialTarget(dx, dy, cy, cx, rowTol, all))
            // Left/Right with nothing level with the selection: in a column layout, the nearest
            // control that way, the closest in height first.
            ?: if (columns && dx != 0) {
                all.filter { (_, p) -> if (dx > 0) p.second - cx > 1f else p.second - cx < -1f }
                    .minByOrNull { (_, p) -> abs(p.first - cy) + abs(p.second - cx) * 0.25f }?.first
            } else null

        if (target == null) return false
        selectedId.value = target
        if (dy != 0) registry[target]?.list?.enter(fromBelow = dy < 0)
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        return true
    }

    /** The control a move lands on among [candidates] (id to (y, x)), or null: the rules
     *  [moveSpatial] describes. */
    private fun spatialTarget(
        dx: Int,
        dy: Int,
        cy: Float,
        cx: Float,
        rowTol: Float,
        candidates: List<Pair<String, Pair<Float, Float>>>,
    ): String? {
        return if (dy != 0) {
            // Vertical: step exactly ONE row in the travel direction, then land on the
            // item in that row whose x is closest to the current x. Row-based (not a
            // per-item distance score) so Up and Down are symmetric and can never skip
            // a row or pick a far diagonal item — the old score could make Up land
            // nowhere useful on the card grid.
            var rowY: Float? = null
            for ((_, p) in candidates) {
                val py = p.first
                if (dy < 0 && py >= cy - rowTol) continue   // need a row strictly above
                if (dy > 0 && py <= cy + rowTol) continue   // need a row strictly below
                rowY = when {
                    rowY == null -> py
                    dy < 0 -> if (py > rowY) py else rowY  // up: highest row still above
                    else -> if (py < rowY) py else rowY    // down: lowest row still below
                }
            }
            val ry = rowY
            if (ry == null) null else {
                var bestId: String? = null
                var bestDx = Float.MAX_VALUE
                for ((id, p) in candidates) {
                    if (abs(p.first - ry) > rowTol) continue
                    val d = abs(p.second - cx)
                    if (d < bestDx) { bestDx = d; bestId = id }
                }
                bestId
            }
        } else {
            // Horizontal: nearest focusable in the dx direction on (roughly) the same row.
            var bestId: String? = null
            var bestScore = Float.MAX_VALUE
            for ((id, p) in candidates) {
                val ddx = p.second - cx
                val ddy = p.first - cy
                val inDir = if (dx > 0) ddx > 1f && abs(ddy) < rowTol
                            else ddx < -1f && abs(ddy) < rowTol
                if (!inDir) continue
                val score = abs(ddx) + abs(ddy) * 4f
                if (score < bestScore) { bestScore = score; bestId = id }
            }
            bestId
        }
    }

    fun adjust(delta: Int): Boolean {
        if (delta == 0) return false
        val item = selectedItem() ?: return false
        val action = if (delta < 0) item.onLeft else item.onRight
        action ?: return false
        action.invoke()
        return true
    }

    // A setting's full description, per row, for Square: the "i" beside it is touch only.
    private val infos = HashMap<String, Pair<String, String>>()

    fun setInfo(id: String, info: Pair<String, String>?) {
        if (info == null) infos.remove(id) else infos[id] = info
    }

    /** Set by Square; the highlighted row's [InfoHint] opens its panel and clears it. */
    val infoRequest = mutableStateOf<Pair<String, String>?>(null)

    /** Square on a highlighted setting with a description: open that description. */
    fun openInfo(): Boolean {
        val item = selectedItem() ?: return false
        val info = infos[item.id] ?: return false
        infoRequest.value = info
        return true
    }

    fun confirm(): Boolean {
        val item = selectedItem() ?: return false
        val before = com.armsx2.MenuSfx.lastPlayedAt()
        item.onConfirm?.invoke() ?: return false
        // If the invoked action was SILENT (didn't already toggle/navigate/etc.), add a generic
        // select blip. This covers custom controls — RetroAchievements, memory-card, texture-pack,
        // BIOS-location, patches/cheats — that route through the nav registry but aren't one of the
        // self-sounding standard widgets. Anything that made its own sound is left alone (no double).
        if (com.armsx2.MenuSfx.lastPlayedAt() == before) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SELECT)
        return true
    }

    fun setScrollVelocity(velocity: Float): Boolean {
        scrollVelocity.floatValue = if (abs(velocity) > 0.08f) velocity.coerceIn(-1f, 1f) else 0f
        return true
    }

    /** Whether this control draws the focus ring. Layer-gated, so a row on a screen sitting
     *  behind a modal goes dark for as long as the modal owns input instead of leaving a
     *  second ring lit on top of the modal's own — two rings on screen at once, with only
     *  one of them answering the pad, is the exact symptom this whole mechanism exists to
     *  prevent. */
    fun isSelected(id: String): Boolean = selectedId.value == id && inActiveLayer(id)

    /** The item a value-adjust or an activation should act on. Falls back to the first item
     *  of the active layer when the selection is missing or belongs to a suspended layer —
     *  the fallback is what stops a stale selection from firing a control the user can no
     *  longer see, which is how Left/Right and A used to reach through a scrim. */
    private fun selectedItem(): Item? {
        val id = selectedId.value
        if (id == null || !inActiveLayer(id)) {
            val first = orderedIds().firstOrNull() ?: return null
            selectedId.value = first
            return registry[first]
        }
        return registry[id]
    }
}

/** One registry entry for a scrolling list. The cursor can move to rows not yet composed. */
internal class ControllerList(private val count: Int) {
    var index by mutableIntStateOf(0)
        private set

    fun enter(fromBelow: Boolean) {
        index = if (fromBelow) count - 1 else 0
    }

    fun keepVisible(first: Int, last: Int) {
        index = index.coerceIn(first, last)
    }

    fun step(delta: Int): Boolean {
        val next = index + delta
        if (next !in 0 until count) return false
        index = next
        return true
    }
}

@Composable
internal fun ControllerAutoScroll(scroll: ScrollState) {
    val density = LocalDensity.current
    // Keeping the selected row on-screen is handled per-row by bringIntoView()
    // in controllerFocusable, which uses the ACTUAL measured layout. The old
    // estimate here (selectedIndex * fixed 44dp row height) over/under-scrolled
    // because rows with descriptions are taller, so it "fought" the selection.
    // This loop only drives the optional right-stick free scroll.
    LaunchedEffect(scroll) {
        var lastFrame = withFrameNanos { it }
        while (true) {
            val frame = withFrameNanos { it }
            val dt = ((frame - lastFrame).coerceAtMost(50_000_000L)).toFloat() / 1_000_000_000f
            lastFrame = frame
            val velocity = SettingsControllerNav.scrollVelocity.floatValue
            if (abs(velocity) > 0.08f && scroll.maxValue > 0) {
                val pxPerSecond = with(density) { 1500.dp.toPx() }
                scroll.scrollBy(velocity * pxPerSecond * dt)
            }
        }
    }
}

/** Marks the calling screen as laid out in side-by-side columns for the controller, for as long as
 *  it is composed (see [SettingsControllerNav.columnScreens]). [strict]: Up/Down never leave the
 *  column (see [SettingsControllerNav.strictColumnScreens]). */
@Composable
internal fun ColumnControllerNav(strict: Boolean = false) {
    DisposableEffect(strict) {
        SettingsControllerNav.columnScreens++
        if (strict) SettingsControllerNav.strictColumnScreens++
        onDispose {
            SettingsControllerNav.columnScreens--
            if (strict) SettingsControllerNav.strictColumnScreens--
        }
    }
}

/** The registry ids used by the shared settings rows. Slider ids may carry an additional
 * composition suffix, but other prefixes must match the whole label. */
internal fun settingsRowMatchesLabel(id: String, label: String): Boolean =
    id == "toggle:$label" || id == "segmented:$label" ||
        id == "segmented-grid:$label" || id == "slider:$label" ||
        id.startsWith("slider:$label:")

internal fun settingsSectionMatchesLabel(id: String, label: String): Boolean = id == "section.$label"

internal fun Modifier.controllerFocusable(
    controllerId: String? = null,
    shape: RoundedCornerShape = RoundedCornerShape(16.dp),
    onConfirm: (() -> Unit)? = null,
    onLeft: (() -> Unit)? = null,
    onRight: (() -> Unit)? = null,
    // False for a stop that should not draw the selection ring, such as the paragraphs of an
    // opened release on the news board, where the card itself carries it
    ring: Boolean = true,
    // What the button is called in PS2 Mode's lists, for a button whose id is not its label's key.
    ps2Label: String? = null,
    // The row's title and full description, opened by Square on a controller.
    info: Pair<String, String>? = null,
    list: ControllerList? = null,
): Modifier = composed {
    // In PS2 Mode (a settings tab composed for its lists, see Ps2Collector), a button is an item
    // that does what the button does, named as the button is: by its id, which for most buttons is
    // its label's key. One that is not named so is left out of the list.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { collector ->
        val label = ps2Label ?: controllerId?.let { com.armsx2.i18n.I18n.find(it) }
        if (label == null || onConfirm == null) return@composed Modifier
        val id = remember { Any() }
        val node = com.armsx2.ui.ps2.Ps2Node.Action("c$controllerId", label) { onConfirm() }
        SideEffect { collector.put(id, node) }
        DisposableEffect(collector) { onDispose { collector.remove(id) } }
        return@composed Modifier.onGloballyPositioned { collector.place(id, it.positionInRoot().y) }
    }
    // Which layer this control belongs to is decided by WHERE IT SITS, not by an argument the
    // call site has to remember to pass. That is what lets an unmodified ToggleRow or slider be
    // dropped inside a modal and layer correctly with no plumbing at all.
    val navLayer = LocalNavLayer.current
    var focused by remember { mutableStateOf(false) }
    val bringIntoView = remember { BringIntoViewRequester() }
    if (controllerId != null) {
        // Upsert the latest closures after every (re)composition so adjust /
        // confirm always run against the CURRENT value (SideEffect runs on each
        // successful recomposition, including the partial ones where only this
        // row re-runs). Remove on dispose so other tabs don't inherit the row.
        SideEffect {
            SettingsControllerNav.register(
                id = controllerId,
                onConfirm = onConfirm,
                onLeft = onLeft,
                onRight = onRight,
                layer = navLayer,
                list = list,
            )
            SettingsControllerNav.setInfo(controllerId, info)
        }
        DisposableEffect(controllerId) {
            onDispose {
                SettingsControllerNav.unregister(controllerId)
                SettingsControllerNav.setInfo(controllerId, null)
            }
        }
    }
    val selected = controllerId != null && SettingsControllerNav.isSelected(controllerId)
    if (controllerId != null) {
        // Scroll the selected row just into view using its real measured bounds.
        LaunchedEffect(selected) {
            if (selected) runCatching { bringIntoView.bringIntoView() }
        }
    }
    this
        .bringIntoViewRequester(bringIntoView)
        .then(
            if (controllerId != null)
                Modifier.onGloballyPositioned {
                    val p = it.positionInRoot()
                    SettingsControllerNav.setPosition(controllerId, p.x, p.y, it.size.width.toFloat())
                }
            else Modifier,
        )
        .onFocusChanged { focused = it.isFocused }
        .onPreviewKeyEvent { event ->
            if (event.type != KeyEventType.KeyDown) return@onPreviewKeyEvent false
            when (event.key.nativeKeyCode) {
                AndroidKeyEvent.KEYCODE_DPAD_CENTER,
                AndroidKeyEvent.KEYCODE_ENTER,
                AndroidKeyEvent.KEYCODE_NUMPAD_ENTER -> {
                    onConfirm?.invoke()
                    onConfirm != null
                }
                // Left/Right adjust the value in place (stepper −/+, dropdown
                // prev/next) when this row has an adjust handler. Consumed
                // only when a handler exists, so plain nav rows still let Left/Right
                // move focus. This is what makes sliders/steppers adjustable with a
                // controller when the row is driven by Compose focus, rather than by
                // the registry's own adjust() path, which the router calls upstream.
                AndroidKeyEvent.KEYCODE_DPAD_LEFT -> {
                    onLeft?.invoke()
                    onLeft != null
                }
                AndroidKeyEvent.KEYCODE_DPAD_RIGHT -> {
                    onRight?.invoke()
                    onRight != null
                }
                else -> false
            }
        }
        .then(
            // Only while the pad drives the UI: Compose focus lands on controls by itself (the
            // first focusable one when the game surface lets go), and under touch a ring there is
            // a selection nobody made.
            if (ring && (focused || selected) && com.armsx2.ui.common.PadInput.active.value) {
                // Driver-safe selection ring: solid inner + translucent outer border. We
                // deliberately avoid Modifier.shadow with a custom ambient/spot color here —
                // Adreno / Mali / Turnip drivers frequently ignore the tint and render the
                // elevation shadow as an ugly opaque BLACK box behind the row (visible only
                // under controller nav, which is what sets `selected`; touch never does).
                // Borders render identically on every driver.
                Modifier.controllerRing(shape)
            } else {
                Modifier
            }
        )
        .focusable()
}

internal fun Modifier.controllerRing(shape: RoundedCornerShape = RoundedCornerShape(14.dp)): Modifier =
    border(3.dp, focusBlue.copy(alpha = 0.30f), shape).border(1.5.dp, focusBlue, shape)

/**
 * Settings that only change how the regular UI looks (its themes, backgrounds and library layout).
 * PS2 Mode draws the console's own screens, so it leaves these out of its lists; they keep their
 * values and apply again in the regular UI.
 */
@Composable
fun RegularUiOnly(content: @Composable () -> Unit) {
    if (com.armsx2.ui.ps2.LocalPs2Collector.current != null) return
    content()
}

/** Thin horizontal divider with left-anchored fade. Mirrors InGameOverlay's
 *  MenuDivider so settings rows tie visually into the existing overlay. */
@Composable
fun SettingsDivider() {
    if (com.armsx2.ui.ps2.LocalPs2Collector.current != null) return
    Box(
        Modifier
            .fillMaxWidth()
            .height(1.dp)
            .background(
                Brush.horizontalGradient(
                    listOf(MaterialTheme.colorScheme.outline.copy(alpha = 0.55f), Color.Transparent)
                )
            ),
    )
}

/** Collapsible settings section: a tappable header (▸ collapsed / ▾ expanded) that
 *  shows or hides its content. Controller-focusable so a gamepad can open it. Shared
 *  by the Fixes / Pad / Performance / Renderer tabs to de-bloat long settings lists.
 *  [initiallyExpanded] lets a tab open its most-used section by default.
 *
 *  This is the de-bloating that the settings screens were built around, and it had stopped
 *  happening: the header rendered as plain text and `content()` was called unconditionally, with
 *  `initiallyExpanded` marked UNUSED_PARAMETER. Every tab was therefore one flat list of every
 *  option it owns — the reason the settings became unusable in landscape. Restoring it shortens
 *  Pad / Renderer / Performance / Advanced all at once.
 *
 *  State is [rememberSaveable] so a rotation does not re-collapse what the user just opened —
 *  landscape being exactly where the long lists hurt most. */
@Composable
fun CollapsibleSection(
    title: String,
    initiallyExpanded: Boolean = false,
    content: @Composable () -> Unit,
) {
    // In PS2 Mode: a list of its own, holding the section's rows.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2CollectedSection(c, "c${androidx.compose.runtime.currentCompositeKeyHash}", title, content = content)
        return
    }
    var expanded by androidx.compose.runtime.saveable.rememberSaveable(title) {
        mutableStateOf(initiallyExpanded)
    }
    if (!expanded && title in LocalSettingsSearchOpenSections.current) {
        // A settings-search jump targets a row (or this header) behind a collapsed section. Open
        // it before the jump selects its destination — the chain names every section to open, so
        // this needs no look at the rows this section would show.
        SideEffect { expanded = true }
    }
    val toggle = {
        expanded = !expanded
        com.armsx2.MenuSfx.play(
            if (expanded) com.armsx2.MenuSfx.Event.TOGGLE_ON else com.armsx2.MenuSfx.Event.TOGGLE_OFF
        )
    }
    Spacer(Modifier.height(12.dp))
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .controllerFocusable("section.$title", onConfirm = toggle)
            .clickable(onClick = toggle)
            .padding(horizontal = 8.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            title,
            color = MaterialTheme.colorScheme.primary,
            fontSize = 18.sp,
            fontWeight = FontWeight.Bold,
            modifier = Modifier.weight(1f),
        )
        Text(
            if (expanded) "▾" else "▸",
            color = MaterialTheme.colorScheme.primary,
            fontSize = 18.sp,
            fontWeight = FontWeight.Bold,
        )
    }
    // Collapsed content is not composed at all, so its rows also drop out of the controller-focus
    // registry — a pad cannot land on a setting the user cannot see. A search jump opens the
    // section (above) before it selects anything, so the destination is always a visible row.
    if (expanded) content()
}

@Composable
fun HelpText(text: String, modifier: Modifier = Modifier) {
    if (com.armsx2.ui.ps2.LocalPs2Collector.current != null) return
    Text(
        text = text,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        fontSize = 14.sp,
        lineHeight = 20.sp,
        modifier = modifier.padding(horizontal = 8.dp, vertical = 8.dp),
    )
}

/**
 * A tappable label with a line under it saying what it does, reachable with the pad like the
 * other rows: the microphone's and the EyeToy camera's permission rows, the microphone test.
 */
@Composable
internal fun DescribedActionRow(controllerId: String, label: String, description: String, onClick: () -> Unit) {
    // PS2 Mode: the action as an item, its words (the microphone test's level) as its value.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action(controllerId, label, sub = description) { onClick() })
        return
    }
    Row(
        Modifier
            .fillMaxWidth()
            .height(64.dp)
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = onClick)
            .controllerFocusable(controllerId, onConfirm = onClick)
            .padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column {
            Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
            Text(description, color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 12.sp)
        }
    }
}

/** Toggle row — label on left, status text on right. Tapping anywhere
 *  on the row flips the value via [onChange]. */
@Composable
fun ToggleRow(
    label: String,
    value: Boolean,
    description: String? = null,
    field: String? = null,
    // The controller focus id; pass one where the same label repeats on a screen.
    focusId: String = label,
    onChange: (Boolean) -> Unit,
) {
    val tint = rowTint(field)
    // In PS2 Mode: a setting with On and Off.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                key = "c${androidx.compose.runtime.currentCompositeKeyHash}",
                title = label,
                // PS2 Mode plays its own sounds.
                editor = com.armsx2.ui.ps2.Ps2Editor.Toggle({ value }, onChange),
                value = { if (value) c.on else c.off },
                description = description,
                mark = tint.mark.ps2(),
            ),
        )
        return
    }
    // Menu SFX: a distinct on/off blip on every flip. Touch, the switch, and the controller's A
    // all route through this, so one wrapper covers every input path.
    val emit: (Boolean) -> Unit = {
        com.armsx2.MenuSfx.play(if (it) com.armsx2.MenuSfx.Event.TOGGLE_ON else com.armsx2.MenuSfx.Event.TOGGLE_OFF)
        onChange(it)
    }
    Surface(
        onClick = { emit(!value) },
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 5.dp)
            .controllerFocusable(
                info = description?.let { label to it },
                controllerId = "toggle:$focusId",
                // Only A flips it, so Left/Right can move focus past the switch without toggling it.
                onConfirm = { emit(!value) },
            ),
        shape = RoundedCornerShape(22.dp),
        color = tint.container,
        border = androidx.compose.foundation.BorderStroke(1.dp, tint.border),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier
                .fillMaxWidth()
                .defaultMinSize(minHeight = if (description == null) 64.dp else 78.dp)
                .padding(horizontal = 16.dp, vertical = 12.dp),
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 18.sp, lineHeight = 23.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.weight(1f).overrideMarker(tint, 23.sp))
                    if (description != null) InfoHint(label, description)
                }
                if (description != null) {
                    Spacer(Modifier.height(3.dp))
                    Text(
                        description,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        fontSize = 14.sp,
                        lineHeight = 19.sp,
                        maxLines = 3,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Spacer(Modifier.width(12.dp))
            Switch(checked = value, onCheckedChange = emit)
        }
    }
}

/** Integer slider row — label + current value on top line, custom slim
 *  slider below. Replaces Material3's chunky default with a Canvas-drawn
 *  slider that matches the overlay's thin-line aesthetic: 3dp track,
 *  tick dots at each discrete step, 5dp thumb with a soft halo. A
 *  sideways drag moves the value and the arrows step it; a tap on the
 *  track does nothing (see [DiscreteSlider]).
 *
 *  [onReset], when non-null, puts a Reset chip on the row and wires the controller's
 *  confirm button to it. Pass null when the value already IS the default — "is there
 *  something to reset" is the caller's question to answer, and it's the same question as
 *  "should the chip show", so the nullability carries both rather than making callers keep
 *  a separate flag in sync. Confirm is otherwise dead on a slider row (left/right do the
 *  adjusting), so this costs the controller no extra focus stops. */
@Composable
fun IntSliderRow(
    label: String,
    value: Int,
    min: Int,
    max: Int,
    description: String? = null,
    valueFormatter: (Int) -> String = { it.toString() },
    onReset: (() -> Unit)? = null,
    field: String? = null,
    onChange: (Int) -> Unit,
) {
    val tint = rowTint(field)
    // In PS2 Mode: a value moved with Left and Right.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                key = "c${androidx.compose.runtime.currentCompositeKeyHash}",
                title = label,
                editor = com.armsx2.ui.ps2.Ps2Editor.Range(
                    min = min.toFloat(),
                    max = max.toFloat(),
                    step = com.armsx2.ui.ps2.ps2IntStep(min, max),
                    get = { value.toFloat() },
                    set = { v -> onChange(Math.round(v).coerceIn(min, max)) },
                    format = { v -> valueFormatter(Math.round(v).coerceIn(min, max)) },
                ),
                value = { valueFormatter(value) },
                description = description,
                mark = tint.mark.ps2(),
                options = onReset?.let { listOf(com.armsx2.ui.ps2.Ps2Option(com.armsx2.i18n.I18n.get("action.reset")) { it() }) }.orEmpty(),
            ),
        )
        return
    }
    // Include the call-site composite-key hash so two sliders that happen to share a
    // label (e.g. the OSD-scale and border-scale rows both labelled "UI Size") get
    // DISTINCT registry ids — otherwise one overwrites the other and the controller
    // skips right over it.
    val sliderId = "slider:$label:${androidx.compose.runtime.currentCompositeKeyHash}"
    // Menu SFX: a soft tick as the value changes (throttled in MenuSfx so a touch drag ticks
    // instead of buzzing) and the reset blip on Reset. Both cover touch and controller — the
    // DiscreteSlider drag / reset chip and the controller's left/right/confirm route through here.
    val onChangeSfx: (Int) -> Unit = { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SLIDER); onChange(it) }
    val onResetSfx: (() -> Unit)? = onReset?.let { r -> { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.RESET); r() } }
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 5.dp)
            .controllerFocusable(
                info = description?.let { label to it },
                controllerId = sliderId,
                onConfirm = onResetSfx,
                onLeft = { onChangeSfx((value - 1).coerceAtLeast(min)) },
                onRight = { onChangeSfx((value + 1).coerceAtMost(max)) },
            ),
        shape = RoundedCornerShape(22.dp),
        color = tint.container,
        border = androidx.compose.foundation.BorderStroke(1.dp, tint.border),
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .defaultMinSize(minHeight = if (description == null) 76.dp else 94.dp)
                .padding(horizontal = 16.dp, vertical = 12.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(modifier = Modifier.weight(1f)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 18.sp, lineHeight = 23.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.weight(1f).overrideMarker(tint, 23.sp))
                        if (description != null) InfoHint(label, description)
                    }
                    if (description != null) {
                        Spacer(Modifier.height(3.dp))
                        Text(
                            description,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            fontSize = 14.sp,
                            lineHeight = 19.sp,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
                TypeableSliderValue(valueFormatter(value)) { typed ->
                    sliderStepForTyped(typed, min, max, valueFormatter)?.let { if (it != value) onChangeSfx(it) }
                }
                if (onReset != null) {
                    Spacer(Modifier.width(10.dp))
                    // Its own Surface rather than a registry row: the controller reaches
                    // this through the slider's confirm, so a second focus stop per
                    // modified parameter would only pad the D-pad walk.
                    Surface(
                        onClick = onResetSfx ?: onReset,
                        shape = RoundedCornerShape(12.dp),
                        color = MaterialTheme.colorScheme.primary.copy(alpha = 0.16f),
                    ) {
                        Text(
                            str("action.reset"),
                            color = MaterialTheme.colorScheme.primary,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
                        )
                    }
                }
            }
            Spacer(Modifier.height(8.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                SliderStepArrow(SLIDER_DOWN_GLYPH, str("common.decrease"), enabled = value > min) {
                    if (value > min) onChangeSfx(value - 1)
                }
                DiscreteSlider(
                    value = value,
                    min = min,
                    max = max,
                    onChange = onChangeSfx,
                    modifier = Modifier.weight(1f),
                )
                SliderStepArrow(SLIDER_UP_GLYPH, str("common.increase"), enabled = value < max) {
                    if (value < max) onChangeSfx(value + 1)
                }
            }
        }
    }
}

/** A sideways swipe moves to the next or previous tab: [onSwipe] gets 1 for a swipe to the left
 *  (the next tab) and -1 for one to the right. A slider or a row that scrolls sideways takes the
 *  drag first and keeps it, and a vertical drag is left to the page's scroll. Once a swipe is ours
 *  it is consumed, which also stops the row it started on from taking it as a tap. */
internal fun Modifier.swipeBetweenTabs(onSwipe: (Int) -> Unit): Modifier = composed {
    val latest by rememberUpdatedState(onSwipe)
    pointerInput(Unit) {
        val slop = viewConfiguration.touchSlop
        val distance = 72.dp.toPx()
        awaitEachGesture {
            val pointer = awaitFirstDown(requireUnconsumed = false).id
            var dx = 0f
            var dy = 0f
            var mode = 0 // 0 undecided, 1 a swipe between tabs, 2 someone else's
            while (true) {
                val change = awaitPointerEvent(PointerEventPass.Main).changes.firstOrNull { it.id == pointer } ?: break
                if (!change.pressed) break
                if (mode == 0 && change.isConsumed) mode = 2
                val d = change.positionChange()
                dx += d.x
                dy += d.y
                if (mode == 0 && (abs(dx) > slop || abs(dy) > slop)) mode = if (abs(dx) > abs(dy) * 1.5f) 1 else 2
                if (mode == 1) change.consume()
            }
            if (mode == 1 && abs(dx) >= distance) latest(if (dx < 0) 1 else -1)
        }
    }
}

internal const val SLIDER_DOWN_GLYPH = "‹"
internal const val SLIDER_UP_GLYPH = "›"

/** One step down or up, at either end of a slider's track: landing the thumb on an exact value is
 *  fiddly on a small screen. Holding the arrow keeps stepping. Not a controller stop of its own,
 *  since left and right on the slider row already step. */
@Composable
internal fun SliderStepArrow(glyph: String, description: String, enabled: Boolean, onStep: () -> Unit) {
    val latestOnStep by rememberUpdatedState(onStep)
    val color = MaterialTheme.colorScheme.primary
    Box(
        modifier = Modifier
            .size(34.dp)
            .clip(CircleShape)
            .semantics {
                contentDescription = description
                role = Role.Button
            }
            .pointerInput(Unit) {
                awaitEachGesture {
                    awaitFirstDown().consume()
                    latestOnStep()
                    // A tap is one step; held past the first pause, it steps until released.
                    var wait = 420L
                    while (true) {
                        val released = withTimeoutOrNull(wait) { waitForUpOrCancellation(); true } ?: false
                        if (released) break
                        latestOnStep()
                        wait = 70L
                    }
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            glyph,
            color = if (enabled) color else color.copy(alpha = 0.32f),
            fontSize = 26.sp,
            lineHeight = 26.sp,
            fontWeight = FontWeight.Bold,
        )
    }
}

/** A slider's value, which can be tapped to type one. [onSubmit] gets the text as typed; the
 *  slider decides what it means (see [sliderStepForTyped]). */
@Composable
internal fun TypeableSliderValue(text: String, onSubmit: (String) -> Unit) {
    val color = MaterialTheme.colorScheme.primary
    var editing by remember { mutableStateOf(false) }
    if (!editing) {
        Text(
            text,
            color = color,
            fontSize = 17.sp,
            fontWeight = FontWeight.Bold,
            modifier = Modifier
                .clip(RoundedCornerShape(8.dp))
                .clickable { editing = true }
                .padding(horizontal = 4.dp, vertical = 2.dp),
        )
    } else {
        val start = remember { firstNumberIn(text)?.let(::plainNumber).orEmpty() }
        var field by remember { mutableStateOf(TextFieldValue(start, TextRange(0, start.length))) }
        val focus = remember { FocusRequester() }
        val keyboard = LocalSoftwareKeyboardController.current
        var hadFocus by remember { mutableStateOf(false) }
        val finish = {
            if (editing) {
                editing = false
                keyboard?.hide()
                onSubmit(field.text)
            }
        }
        LaunchedEffect(Unit) { focus.requestFocus() }
        BasicTextField(
            value = field,
            onValueChange = { field = it },
            singleLine = true,
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Done),
            keyboardActions = KeyboardActions(onDone = { finish() }),
            textStyle = TextStyle(color = color, fontSize = 17.sp, fontWeight = FontWeight.Bold, textAlign = TextAlign.End),
            cursorBrush = SolidColor(color),
            modifier = Modifier
                .width(92.dp)
                .focusRequester(focus)
                .onFocusChanged { if (it.isFocused) hadFocus = true else if (hadFocus) finish() }
                .border(1.5.dp, color, RoundedCornerShape(8.dp))
                .padding(horizontal = 8.dp, vertical = 4.dp),
        )
    }
}

/** The first number in a slider label ("59.94 Hz" is 59.94, "2×" is 2), or null for one with
 *  none ("Off"). A decimal comma counts, since labels are formatted in the user's locale. */
internal fun firstNumberIn(text: String): Double? =
    Regex("-?\\d+(?:[.,]\\d+)?").find(text)?.value?.replace(',', '.')?.toDoubleOrNull()

private fun plainNumber(d: Double): String = if (d % 1.0 == 0.0) d.toLong().toString() else d.toString()

/** The step of [min]..[max] whose label shows the number typed, or the closest one, so a value is
 *  typed in the units the slider shows rather than its internal step. A step labelled without a
 *  number ("Off", "Unlimited") is chosen by typing its label, or a number past that end. */
internal fun sliderStepForTyped(typed: String, min: Int, max: Int, format: (Int) -> String): Int? {
    val text = typed.trim()
    if (text.isEmpty()) return null
    val number = firstNumberIn(text)
        ?: return (min..max).firstOrNull { format(it).equals(text, ignoreCase = true) }
    var best: Int? = null
    var bestDistance = Double.MAX_VALUE
    var lowest = Double.MAX_VALUE
    var highest = -Double.MAX_VALUE
    for (step in min..max) {
        val shown = firstNumberIn(format(step)) ?: continue
        lowest = minOf(lowest, shown)
        highest = maxOf(highest, shown)
        val distance = abs(shown - number)
        if (distance < bestDistance) { best = step; bestDistance = distance }
    }
    if (number < lowest && firstNumberIn(format(min)) == null) return min
    if (number > highest && firstNumberIn(format(max)) == null) return max
    return best
}

/** Custom slim discrete slider. Canvas-drawn so we don't have to fight
 *  Material's default touch target / thumb sizing. The thumb sits at the
 *  current step, tick dots mark every step in the range, and the active
 *  track fills from min to the current value in PS2 blue. */
@Composable
internal fun DiscreteSlider(
    value: Int,
    min: Int,
    max: Int,
    onChange: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    val steps = (max - min).coerceAtLeast(1)
    val frac = ((value - min).toFloat() / steps.toFloat()).coerceIn(0f, 1f)
    // pointerInput is keyed only on (min, max), so its gesture coroutine captures
    // the onChange lambda from first composition and never restarts. That stale
    // lambda also captures a stale Settings snapshot, so editing one slider after
    // another reverted the first (the EE Cycle Rate/Skip bug). Route every gesture
    // through the always-current lambda instead.
    val latestOnChange by rememberUpdatedState(onChange)
    val activeColor = MaterialTheme.colorScheme.primary
    val inactiveTrackColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.12f)
    val inactiveTickColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.35f)
    val thumbHighlight = MaterialTheme.colorScheme.onPrimary

    Box(
        modifier = modifier
            .fillMaxWidth()
            .height(28.dp)
            .pointerInput(min, max) {
                // -- Approach C: axis-arbitrated gesture, built from first principles on
                // awaitPointerEvent so the parent verticalScroll and this slider never
                // both act on the same drag.
                //
                // The slider lives inside a Column with Modifier.verticalScroll. That
                // scroll container installs its OWN pointer handler that, once it detects
                // vertical touch-slop, starts consuming the drag (marking each change as
                // consumed) to move the list. Our handler must therefore:
                //   1. Never mutate the value on a bare touch-down (the OLD bug: down
                //      immediately jogged the slider even when the user meant to scroll).
                //   2. Wait past touch-slop and decide by DOMINANT AXIS:
                //        - vertical wins  -> do nothing, leave the change UNconsumed so
                //          the parent verticalScroll takes over and scrolls the list.
                //        - horizontal wins -> claim the pointer (consume) and drive the
                //          value, following the finger live until lift.
                //   3. Stay ONE awaitEachGesture so tap + drag share the same pointer and
                //      a drag doesn't stall after its first jump (the OTHER old bug).
                //   4. Route every value write through latestOnChange (never the captured
                //      onChange), so editing this slider can't revert a sibling.
                val edgePx = 6.dp.toPx()
                fun frac(x: Float): Float {
                    val usable = (size.width - edgePx * 2).coerceAtLeast(1f)
                    return ((x - edgePx) / usable).coerceIn(0f, 1f)
                }
                fun commit(x: Float) {
                    latestOnChange(min + (frac(x) * steps).roundToInt())
                }
                val slop = viewConfiguration.touchSlop

                awaitEachGesture {
                    // awaitFirstDown(requireUnconsumed = false): suspends until the first
                    // pointer presses inside our bounds, returning that PointerInputChange.
                    // We do NOT consume it and we do NOT touch the value yet — a touch-down
                    // that turns into a vertical scroll must leave the slider untouched.
                    val down = awaitFirstDown(requireUnconsumed = false)
                    val pointerId: PointerId = down.id
                    var totalDx = 0f
                    var totalDy = 0f
                    var mode = 0 // 0 = undecided, 1 = horizontal (ours), 2 = vertical (parent's)

                    // Accumulate motion until we cross touch-slop, then lock the axis.
                    // Pass ordering is the whole reason this works: the slider is a
                    // DESCENDANT of the verticalScroll node, and on PointerEventPass.Main
                    // events dispatch child -> ancestor. So on Main WE (the child) see each
                    // move BEFORE verticalScroll does. If we lock horizontal and consume,
                    // the parent never gets an unconsumed move and cannot scroll. If we lock
                    // vertical and DON'T consume, verticalScroll — running right after us on
                    // the same Main event — receives the unconsumed move and scrolls. The
                    // isConsumed early-out below is a belt-and-suspenders guard for the rare
                    // case some other node consumed first; it is not the primary mechanism.
                    while (mode == 0) {
                        val event = awaitPointerEvent(PointerEventPass.Main)
                        val change = event.changes.firstOrNull { it.id == pointerId } ?: break
                        if (!change.pressed) break // lifted before slop -> treat as tap below

                        // If an ancestor already consumed this change (e.g. the parent's
                        // vertical-scroll handler locked the drag), concede: vertical wins,
                        // stop arbitrating, and never write the value.
                        if (change.isConsumed) { mode = 2; break }

                        val d = change.positionChange() // per-event delta in local px
                        totalDx += d.x
                        totalDy += d.y
                        if (abs(totalDx) >= slop || abs(totalDy) >= slop) {
                            // Dominant-axis decision at the moment slop is first crossed.
                            mode = if (abs(totalDx) >= abs(totalDy)) 1 else 2
                        }
                    }

                    when (mode) {
                        1 -> {
                            // Horizontal drag is ours. Seed the value from the current finger
                            // position, then follow it live. Consume each change so the parent
                            // verticalScroll can't also steal this gesture.
                            var pos = down.position.x + totalDx
                            commit(pos)
                            var active = true
                            while (active) {
                                val event = awaitPointerEvent(PointerEventPass.Main)
                                val change = event.changes.firstOrNull { it.id == pointerId }
                                if (change == null || !change.pressed) { active = false }
                                else {
                                    pos = change.position.x
                                    commit(pos)
                                    change.consume() // claim it; blocks parent scroll
                                }
                            }
                        }
                        2 -> {
                            // Vertical won (or the parent already claimed it). Do nothing:
                            // leave every change UNconsumed so Modifier.verticalScroll drives
                            // the list. The slider value is never modified.
                        }
                        else -> {
                            // mode == 0: the pointer lifted before either axis crossed slop, a tap.
                            // A tap leaves the value alone. The touch that stops a scrolling page,
                            // or one meant for the row beside it, lands here as often as a meant
                            // one, and would set the setting to wherever it fell, unseen: a Display
                            // FPS Cap of 1 looks like a broken emulator. A drag moves the value;
                            // the arrows and the typed value make exact changes.
                        }
                    }
                }
            },
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val edgePx = 6.dp.toPx()
            val usable = (size.width - edgePx * 2).coerceAtLeast(1f)
            val centerY = size.height / 2f
            val trackThickness = 4.dp.toPx()
            val trackY = centerY - trackThickness / 2f

            // Inactive track (full width between edge insets).
            drawRoundRect(
                color = inactiveTrackColor,
                topLeft = Offset(edgePx, trackY),
                size = Size(usable, trackThickness),
                cornerRadius = CornerRadius(trackThickness / 2f),
            )
            // Active fill (min → current value).
            drawRoundRect(
                color = activeColor,
                topLeft = Offset(edgePx, trackY),
                size = Size(usable * frac, trackThickness),
                cornerRadius = CornerRadius(trackThickness / 2f),
            )

            // Tick dots — only when the step count is small enough to read.
            // Cycle Rate is -3..3 (7 steps), Cycle Skip is 0..3 (4 steps),
            // both well within range. For wider sliders the ticks would
            // crowd, so we skip them.
            if (steps in 2..12) {
                val tickRadius = 2.dp.toPx()
                for (i in 0..steps) {
                    val tickFrac = i.toFloat() / steps
                    val tickX = edgePx + usable * tickFrac
                    val onActive = tickFrac <= frac
                    drawCircle(
                        color = if (onActive) activeColor else inactiveTickColor,
                        radius = tickRadius,
                        center = Offset(tickX, centerY),
                    )
                }
            }

            // Thumb: outer halo + solid body + inner highlight pip. The
            // halo softens the dot against the dim backdrop without making
            // the thumb feel as heavy as Material's default 20dp circle.
            val thumbX = edgePx + usable * frac
            drawCircle(
                color = activeColor.copy(alpha = 0.25f),
                radius = 11.dp.toPx(),
                center = Offset(thumbX, centerY),
            )
            drawCircle(
                color = activeColor,
                radius = 8.dp.toPx(),
                center = Offset(thumbX, centerY),
            )
            drawCircle(
                color = thumbHighlight,
                radius = 2.5.dp.toPx(),
                center = Offset(thumbX, centerY),
            )
        }
    }
}

/** Segmented chooser row — label on left, horizontal chip strip on right.
 *  Each option is a tappable chip; selected chip highlights in PS2 blue.
 *  Suitable for short option lists (3–6) — for longer lists prefer a
 *  dropdown widget (TODO when needed). */
@Composable
fun SegmentedRow(
    label: String,
    options: List<String>,
    selectedIndex: Int,
    description: String? = null,
    field: String? = null,
    enabledCount: Int = options.size,
    onChange: (Int) -> Unit,
) {
    val tint = rowTint(field)
    // Keep unavailable trailing choices visible on touch. Neither the pad nor
    // the PS2 list editor may enter a disabled choice.
    val count = enabledCount.coerceIn(0, options.size)
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        ps2Choice(c, label, if (count == options.size) options else options.take(count), selectedIndex, description, tint, onChange)
        return
    }
    // Menu SFX: a select blip when the chosen option changes — covers the chip tap and the
    // controller's confirm/left/right, which all route through onChange.
    val emit: (Int) -> Unit = { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SELECT); onChange(it) }
    Box(
        Modifier
            .fillMaxWidth()
            .padding(vertical = 5.dp)
            .clip(RoundedCornerShape(22.dp))
            .background(tint.container)
            .border(1.dp, tint.border, RoundedCornerShape(22.dp))
            .controllerFocusable(
                info = description?.let { label to it },
                controllerId = "segmented:$label",
                onConfirm = {
                    if (count > 0)
                        emit((selectedIndex + 1).floorMod(count))
                },
                onLeft = {
                    if (count > 0)
                        emit((selectedIndex - 1).coerceAtLeast(0))
                },
                onRight = {
                    if (count > 0)
                        emit((selectedIndex + 1).coerceAtMost(count - 1))
                },
            )
            .padding(vertical = 14.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Column {
            Row(
                modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 18.sp, lineHeight = 23.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.weight(1f).overrideMarker(tint, 23.sp))
                if (description != null) InfoHint(label, description)
            }
            if (description != null) {
                Spacer(Modifier.height(3.dp))
                Text(
                    description,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    fontSize = 14.sp,
                    lineHeight = 19.sp,
                    maxLines = 3,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(horizontal = 16.dp),
                )
            }
            Spacer(Modifier.height(10.dp))
            Row(
                modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 16.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                options.forEachIndexed { idx, option ->
                    val enabled = idx < count
                    val on = idx == selectedIndex
                    Box(
                        Modifier
                            .defaultMinSize(minHeight = 42.dp)
                            .alpha(if (enabled) 1f else 0.38f)
                            .clip(RoundedCornerShape(12.dp))
                            .background(if (on) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface)
                            .border(
                                1.dp,
                                if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline.copy(alpha = 0.55f),
                                RoundedCornerShape(12.dp),
                            )
                            .clickable(enabled = enabled) { emit(idx) }
                            .padding(horizontal = 13.dp, vertical = 8.dp),
                    ) {
                        Text(
                            option,
                            color = if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                            fontSize = 14.sp,
                            fontWeight = FontWeight.Bold,
                        )
                    }
                }
            }
        }
    }
}

/** One choice as a chip of its own, highlighted as [SegmentedRow] highlights the option in force. */
@Composable
internal fun ChoiceChip(
    label: String,
    selected: Boolean,
    controllerId: String,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(12.dp)
    val colors = MaterialTheme.colorScheme
    FilterChip(
        selected = selected,
        onClick = onClick,
        label = {
            Text(
                label,
                fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        },
        modifier = modifier.controllerFocusable(controllerId, shape, onConfirm = onClick),
        shape = shape,
        colors = FilterChipDefaults.filterChipColors(
            selectedContainerColor = colors.primaryContainer,
            selectedLabelColor = colors.primary,
        ),
        border = FilterChipDefaults.filterChipBorder(
            enabled = true,
            selected = selected,
            selectedBorderColor = colors.primary,
            selectedBorderWidth = 1.dp,
        ),
    )
}

/** Multi-row variant for longer option lists. Keeps deinterlacing / hardware
 *  download choices readable inside the compact in-game overlay instead of
 *  letting a long chip strip run off-screen. */
@Composable
fun SegmentedGridRow(
    label: String,
    options: List<String>,
    selectedIndex: Int,
    columns: Int = 3,
    description: String? = null,
    field: String? = null,
    onChange: (Int) -> Unit,
) {
    val tint = rowTint(field)
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        ps2Choice(c, label, options, selectedIndex, description, tint, onChange)
        return
    }
    Box(
        Modifier
            .fillMaxWidth()
            .padding(vertical = 5.dp)
            .clip(RoundedCornerShape(22.dp))
            .background(tint.container)
            .border(1.dp, tint.border, RoundedCornerShape(22.dp))
            .controllerFocusable(
                info = description?.let { label to it },
                controllerId = "segmented-grid:$label",
                onConfirm = {
                    if (options.isNotEmpty())
                        onChange((selectedIndex + 1).floorMod(options.size))
                },
                onLeft = {
                    if (options.isNotEmpty())
                        onChange((selectedIndex - 1).coerceAtLeast(0))
                },
                onRight = {
                    if (options.isNotEmpty())
                        onChange((selectedIndex + 1).coerceAtMost(options.lastIndex))
                },
            )
            .padding(horizontal = 16.dp, vertical = 14.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Column {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 18.sp, lineHeight = 23.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.weight(1f).overrideMarker(tint, 23.sp))
                if (description != null) InfoHint(label, description)
            }
            if (description != null) {
                Spacer(Modifier.height(3.dp))
                Text(
                    description,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    fontSize = 14.sp,
                    lineHeight = 19.sp,
                    maxLines = 3,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Spacer(Modifier.height(10.dp))
            val visibleColumns = columns.coerceIn(1, 3)
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                options.chunked(visibleColumns).forEachIndexed { rowIndex, rowOptions ->
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                        rowOptions.forEachIndexed { colIndex, option ->
                            val idx = rowIndex * visibleColumns + colIndex
                            val on = idx == selectedIndex
                            Box(
                                Modifier
                                    .weight(1f)
                                    .defaultMinSize(minHeight = 50.dp)
                                    .clip(RoundedCornerShape(12.dp))
                                    .background(if (on) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface)
                                    .border(
                                        1.dp,
                                        if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline.copy(alpha = 0.55f),
                                        RoundedCornerShape(12.dp),
                                    )
                                    .clickable { onChange(idx) }
                                    .padding(horizontal = 7.dp, vertical = 8.dp),
                                contentAlignment = Alignment.Center,
                            ) {
                                Text(
                                    option,
                                    color = if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                                    fontSize = 14.sp,
                                    lineHeight = 17.sp,
                                    fontWeight = FontWeight.Bold,
                                    maxLines = 2,
                                    textAlign = TextAlign.Center,
                                )
                            }
                        }
                        repeat(visibleColumns - rowOptions.size) {
                            Spacer(Modifier.weight(1f))
                        }
                    }
                }
            }
        }
    }
}

private fun Int.floorMod(modulus: Int): Int =
    if (modulus <= 0) 0 else ((this % modulus) + modulus) % modulus

/** A row of choices, in PS2 Mode: a setting whose value steps through them. */
@Composable
private fun ps2Choice(
    c: com.armsx2.ui.ps2.Ps2Collector,
    label: String,
    options: List<String>,
    selectedIndex: Int,
    description: String?,
    tint: RowTint,
    onChange: (Int) -> Unit,
) {
    com.armsx2.ui.ps2.Ps2Collected(
        c,
        com.armsx2.ui.ps2.Ps2Node.Setting(
            key = "c${androidx.compose.runtime.currentCompositeKeyHash}",
            title = label,
            editor = com.armsx2.ui.ps2.Ps2Editor.Choice(options, { selectedIndex }, onChange),
            value = { options.getOrNull(selectedIndex).orEmpty() },
            description = description,
            mark = tint.mark.ps2(),
        ),
    )
}

/** An override mark as PS2 Mode carries it: 0 none, 1 the game database's, 2 the player's. */
internal fun OverrideMark.ps2(): Int = when (this) {
    OverrideMark.None -> 0
    OverrideMark.GameDb -> 1
    OverrideMark.User -> 2
}

@Composable
internal fun InfoHint(title: String, message: String) {
    var open by remember { mutableStateOf(false) }
    // Square on this row (SettingsControllerNav.openInfo).
    val request = SettingsControllerNav.infoRequest.value
    LaunchedEffect(request) {
        if (request != null && request.first == title && request.second == message) {
            SettingsControllerNav.infoRequest.value = null
            open = true
        }
    }
    Box(
        modifier = Modifier
            .padding(start = 8.dp)
            .size(22.dp)
            .clip(androidx.compose.foundation.shape.CircleShape)
            .background(MaterialTheme.colorScheme.primaryContainer)
            .clickable { open = true },
        contentAlignment = Alignment.Center,
    ) {
        Text("i", color = MaterialTheme.colorScheme.primary, fontSize = 13.sp, fontWeight = FontWeight.Bold)
    }
    if (open) {
        androidx.compose.runtime.DisposableEffect(Unit) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_OPEN)
            onDispose { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_CLOSE) }
        }
        // The shared acknowledgement panel: same card, same scrolling body, so a setting
        // description behaves exactly like an error notice and neither can drift from the other.
        com.armsx2.ui.common.NotifyOverlay(
            title = title,
            message = message,
            onDismiss = { open = false },
            buttonLabel = str("action.close"),
            idPrefix = "info:$title",
        )
    }
}

/** A scroll indicator drawn down the right edge of a vertically-scrolled
 *  container, inside a DEDICATED right gutter so the rows never sit under it.
 *
 *  Layout (Approach C): the modifier reserves a fixed [gutter] column on the
 *  right via `.padding(end = gutter)` and draws the thumb INTO that gutter with
 *  a small [edgeInset] off the very edge, so:
 *    - sliders / rows are inset by [gutter] and can no longer be caught while
 *      you drag the scrollbar (the user's "too close" / "I still hit sliders"
 *      complaint), and
 *    - the bar reads as a proper, wider, grabbable indicator rather than a hair
 *      pinned to the pixel edge.
 *
 *  Modifier ORDER matters and is the whole trick:
 *    this.drawWithContent{…}.padding(end = gutter)
 *  drawWithContent is the OUTER node, so its `size.width` is the FULL width and
 *  it can paint the thumb in the gutter. padding is the INNER node, so it insets
 *  the scrollable content (the Column's rows) by [gutter], leaving that column
 *  empty for the bar. Because this whole modifier is applied AFTER
 *  `.verticalScroll(state)`, the gutter/inset belongs to the fixed viewport and
 *  does not scroll away.
 *
 *  Visible only when there IS content to scroll. The thumb's height reflects how
 *  much of the content fits on screen; its position reflects scroll progress.
 *  Non-interactive (indicator only) so it can never fight verticalScroll's own
 *  pointer handling — apply it right after `.verticalScroll(state)`. */
fun Modifier.verticalScrollbar(
    state: ScrollState,
    width: Dp = 4.dp,
    gutter: Dp = 6.dp,
    edgeInset: Dp = 1.dp,
    color: Color = Color(0x99718097),
    minThumb: Dp = 28.dp,
): Modifier = this
    .drawWithContent {
        drawContent()
        val max = state.maxValue
        if (max <= 0) return@drawWithContent // fits on screen -> no bar
        val viewport = size.height
        val content = viewport + max // total scrollable content height
        val w = width.toPx()
        val inset = edgeInset.toPx()
        val thumb = (viewport * viewport / content).coerceAtLeast(minThumb.toPx())
        val track = (viewport - thumb).coerceAtLeast(0f)
        val y = (state.value.toFloat() / max) * track
        // size.width is the FULL width here (drawWithContent is the outer node),
        // so the bar sits in the reserved gutter, inset from the very edge.
        drawRoundRect(
            color = color,
            topLeft = Offset(size.width - w - inset, y),
            size = Size(w, thumb),
            cornerRadius = CornerRadius(w / 2f, w / 2f),
        )
    }
    // Reserve the gutter: this padding is the INNER node, so it insets the
    // scrollable rows (not the bar) and keeps them out from under the indicator.
    .padding(end = gutter)
