package com.armsx2.ui.settings

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.isSpecified
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.config.ConfigStore
import com.armsx2.config.GameDbOverrides
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.config.valueDiffers
import com.armsx2.i18n.str
import com.armsx2.ui.InGameOverlay
import org.json.JSONObject

enum class OverrideMark {
    None,

    /** The value is what the game database sets for the game being edited. */
    GameDb,

    /** On a game's screen, a change from the inherited value. On the global screen, a value that is not what it
     *  was when the app was installed. */
    User,
}

internal fun decideMark(
    field: String,
    gameDbSetsIt: Boolean,
    shown: Any?,
    inherited: Any?,
): OverrideMark = when {
    field == "upscaleFloat" || field == "aspectRatio" || field == "displayBilinear" -> OverrideMark.None
    gameDbSetsIt -> OverrideMark.GameDb
    valueDiffers(shown, inherited) -> OverrideMark.User
    else -> OverrideMark.None
}

/**
 * Which settings rows get a mark, for the settings on screen right now.
 *
 * A row names its setting by the key [Settings.toJson] uses (the `field` parameter of the row
 * widgets), which is also the key the per-game store and the Reset buttons use. Keying on that
 * rather than on a Kotlin property keeps this independent of how [Settings] is grouped.
 *
 * [current] builds one instance from [InGameOverlay]'s settings, scope and serial and reuses it
 * until one of them changes or something is stored, so the work runs once per change rather than
 * once per row. The settings it holds are what the screen shows, which on a game's screen already include the
 * database's values ([ConfigStore.resolveForDisplay]); which entries apply is decided on what is
 * stored.
 */
internal class OverrideMarks(
    private val settings: Settings,
    private val serial: String?,
    private val scope: SettingsScope,
) {
    private val json: JSONObject by lazy { settings.toJson() }
    private val marks = HashMap<String, OverrideMark>()

    /** The game on a per-game screen, null on a global one. */
    private val gameKey: String? = serial?.takeIf { it.isNotBlank() && scope == SettingsScope.Game }

    /** The game's own values, read once per snapshot. */
    private val overrides: JSONObject? by lazy { gameKey?.let(ConfigStore::loadOverrides) }

    private val gameDb: GameDbView? by lazy { gameDbView() }

    /** Whether the game database has anything to say about the game on screen. */
    val hasGameDb: Boolean get() = gameDb != null

    private val global by lazy { ConfigStore.loadGlobal() }
    private val globalJson by lazy { global.toJson() }

    fun markFor(field: String): OverrideMark = marks.getOrPut(field) {
        val inherited = when {
            gameKey == null -> DEFAULTS.opt(field)
            overrides?.has(field) != true -> json.opt(field)
            else -> gameDb?.inheritedValue(field) ?: globalJson.opt(field)
        }
        decideMark(field, gameDb?.drives(field) == true, json.opt(field), inherited)
    }

    /** What the database does to the game on screen. Null where it does nothing: global scope, no
     *  entry for the game, or every entry switched off or not applying. */
    private fun gameDbView(): GameDbView? {
        val key = gameKey ?: return null
        val entries = GameDbOverrides.entriesFor(key)
        if (entries.isEmpty()) return null

        val stored = overrides?.let { Settings.merge(global, it) } ?: global
        // Which keys the game's own settings claim depends on WHICH fields it has overrides for,
        // not on their values, so a slider drag does not redo the probing.
        val memo = memoFor(key)
        val overridden = overrides?.keys()?.asSequence()?.toSet().orEmpty()
        if (memo.overridden != overridden) {
            memo.claims = overrides?.let {
                runCatching { GameDbOverrides.fieldsDriving(it, stored, global) }.getOrNull()
            }.orEmpty()
            memo.overridden = overridden
        }

        val claims = memo.claims
        val claimed = claims.values.flatten().toSet()
        val off = GameDbOverrides.switchedOff(overrides)
        val manualHardwareFixes = stored.anyUserHackEnabled()
        val inForce = HashSet<String>()
        val outranked = ArrayList<GameDbOverrides.Entry>()
        for (entry in entries) {
            when (GameDbOverrides.stateOf(entry, off, claimed, stored, manualHardwareFixes)) {
                GameDbOverrides.EntryState.InForce -> inForce.addAll(entry.keys)
                GameDbOverrides.EntryState.YourSetting -> outranked.add(entry)
                else -> Unit
            }
        }
        return if (inForce.isEmpty() && outranked.isEmpty()) null else GameDbView(inForce, outranked, claims)
    }

    private inner class GameDbView(
        /** "section/key" of every database entry in force for this game. */
        val inForce: Set<String>,
        /** Entries a setting the player chose for this game outranks. */
        val outranked: List<GameDbOverrides.Entry>,
        val claims: Map<String, Set<String>>,
    ) {
        // Only needed when a field has not been looked up yet.
        private val effective: Map<String, String> by lazy { settings.emittedKeys() }

        /** The database-contended keys [field] moves, or null if that could not be worked out. */
        private fun keysOf(field: String): Set<String>? =
            GameDbOverrides.keysDrivenBy(field, json, globalJson.opt(field), { effective }, GameDbOverrides.claimingKeys())

        /** Whether changing [field] would move a key the database is setting. */
        fun drives(field: String): Boolean =
            inForce.isNotEmpty() && keysOf(field)?.any { it in inForce } == true

        // Release just this field. Other settings can still disable a fix or claim its keys.
        fun inheritedValue(field: String): Any? {
            val keys = claims[field] ?: return null
            if (outranked.none { entry -> entry.keys.any { it in keys } }) return null
            val remaining = JSONObject()
            overrides?.let { saved ->
                saved.keys().forEach { if (it != field) remaining.put(it, saved.get(it)) }
            }
            val stored = Settings.merge(global, remaining)
            val claimed = claims.filterKeys { it != field }.values.flatten().toSet()
            return GameDbOverrides.displayValues(
                GameDbOverrides.entriesFor(gameKey), GameDbOverrides.switchedOff(remaining), claimed, stored,
            )[field]
        }
    }

    /** What survives a change of value for one game: which keys its overrides claim. */
    private class Memo(val serial: String) {
        var overridden: Set<String>? = null
        var claims: Map<String, Set<String>> = emptyMap()
    }

    companion object {
        private val DEFAULTS: JSONObject by lazy { Settings().toJson() }

        private var cached: OverrideMarks? = null
        private var cachedAt = 0
        private var memo: Memo? = null

        private fun memoFor(serial: String): Memo =
            memo?.takeIf { it.serial == serial } ?: Memo(serial).also { memo = it }

        /** Reads InGameOverlay's and ConfigStore's state, so a composable that calls this recomposes when it changes. */
        fun current(): OverrideMarks {
            val settings = InGameOverlay.settingsState.value
            val scope = InGameOverlay.settingsScope.value
            val serial = InGameOverlay.currentSerial.value
            // Switching off a database entry that sets a value the player has anyway changes only the store.
            val writes = ConfigStore.writes.intValue
            cached?.let { if (cachedAt == writes && it.settings === settings && it.scope == scope && it.serial == serial) return it }
            cachedAt = writes
            return OverrideMarks(settings, serial, scope).also { cached = it }
        }
    }
}

/** Soft purple. Next to the red it stays distinguishable under red-green colour blindness (purple
 *  reads as blue, the red as tan). */
private val GameDbTint = Color(0xFFA384DB)

/** Dusty rose rather than a warning red: this is a note that something was changed, not an error. */
private val UserTint = Color(0xFFC77878)

/** How much of the tint is mixed into a row's fill. The border carries the rest. */
private const val FILL_STRENGTH = 0.26f
private const val BORDER_ALPHA = 0.60f

/** The quick menu's rows are drawn fainter than the settings screen's, and a tint mixed into a
 *  faint fill barely shows, so a tinted row is never fainter than this. */
private const val TINTED_MIN_FILL_ALPHA = 0.60f

private val MARKER_SIZE = 8.dp

private val MARKER_GAP = 3.dp

internal class RowTint(val container: Color, val border: Color, val mark: OverrideMark = OverrideMark.None)

private fun OverrideMark.accent(): Color? = when (this) {
    OverrideMark.GameDb -> GameDbTint
    OverrideMark.User -> UserTint
    OverrideMark.None -> null
}

/**
 * The fill and border for a row that edits [field] (null: not a [Settings] field, so never marked).
 * [fillAlpha] and [outlineAlpha] are how faint the row is drawn unmarked: the settings screen's
 * rows and the in-game quick menu's differ.
 */
@Composable
internal fun rowTint(field: String?, fillAlpha: Float = 0.72f, outlineAlpha: Float = 0.46f): RowTint {
    val base = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = fillAlpha)
    val outline = MaterialTheme.colorScheme.outline.copy(alpha = outlineAlpha)
    val mark = field?.let { OverrideMarks.current().markFor(it) } ?: OverrideMark.None
    val tint = mark.accent() ?: return RowTint(base, outline)
    return RowTint(
        container = lerp(base.copy(alpha = 1f), tint, FILL_STRENGTH).copy(alpha = maxOf(fillAlpha, TINTED_MIN_FILL_ALPHA)),
        border = tint.copy(alpha = BORDER_ALPHA),
        mark = mark,
    )
}

/**
 * A small shape just before a row's label, level with its first line, so the two marks differ by
 * shape as well as by colour: a diamond for the game database, a circle for the player. Put it on
 * the label's own text, not the row: it is drawn in the row's padding beside the label, so it
 * follows the label wherever the widget lays it out and moves nothing. [lineHeight] is the label's.
 */
internal fun Modifier.overrideMarker(tint: RowTint, lineHeight: TextUnit): Modifier {
    val color = tint.mark.accent() ?: return this
    return drawWithContent {
        drawContent()
        val radius = MARKER_SIZE.toPx() / 2f
        val reach = MARKER_GAP.toPx() + radius
        val x = if (layoutDirection == LayoutDirection.Rtl) size.width + reach else -reach
        val line = if (lineHeight.isSpecified) lineHeight else 20.sp
        drawMarker(tint.mark, color, Offset(x, line.toPx() / 2f), radius)
    }
}

private fun DrawScope.drawMarker(mark: OverrideMark, color: Color, center: Offset, radius: Float) {
    when (mark) {
        OverrideMark.GameDb -> {
            // A little larger than the circle's radius so the two read as the same weight.
            val r = radius * 1.2f
            val diamond = Path().apply {
                moveTo(center.x, center.y - r)
                lineTo(center.x + r, center.y)
                lineTo(center.x, center.y + r)
                lineTo(center.x - r, center.y)
                close()
            }
            drawPath(diamond, color)
        }
        OverrideMark.User -> drawCircle(color, radius, center)
        OverrideMark.None -> Unit
    }
}

/** One line saying what the marks mean. The database mark is only listed where there is a database
 *  entry in force to explain. */
@Composable
internal fun OverrideLegend() {
    val marks = OverrideMarks.current()
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 2.dp),
        horizontalArrangement = Arrangement.spacedBy(16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (marks.hasGameDb) LegendItem(OverrideMark.GameDb, str("legend.gameDb"), Modifier.weight(1f, fill = false))
        LegendItem(OverrideMark.User, str("legend.changed"), Modifier.weight(1f, fill = false))
    }
}

@Composable
private fun LegendItem(mark: OverrideMark, text: String, modifier: Modifier) {
    val color = mark.accent() ?: return
    Row(modifier, verticalAlignment = Alignment.CenterVertically) {
        Canvas(Modifier.size(MARKER_SIZE + 2.dp)) {
            drawMarker(mark, color, Offset(size.width / 2f, size.height / 2f), MARKER_SIZE.toPx() / 2f)
        }
        Spacer(Modifier.width(6.dp))
        Text(text, color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 12.sp, lineHeight = 15.sp, maxLines = 2)
    }
}
