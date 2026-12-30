package com.armsx2.ui.home

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/**
 * Controller-navigable on-screen keyboard for library search.
 *
 * The system IME can't be driven by a D-pad — Compose consumes D-pad key events for
 * focus traversal before the keyboard ever sees them — so on a handheld the only
 * reliable controller text entry is our own key grid. Touch still uses the normal
 * system keyboard when you tap the search field; this is the CONTROLLER path, opened by
 * A on the Search zone and driven from dispatchKeyEvent while [visible]. The keys are
 * also tappable (52dp tall, weight-filled), so touch works here too.
 */
object LibraryKeyboard {
    val visible = mutableStateOf(false)
    val row = mutableIntStateOf(0)
    val col = mutableIntStateOf(0)

    /** Caps-lock toggle: letter keys emit + render uppercase while true. Sticky until toggled off. */
    val shifted = mutableStateOf(false)

    /** Live buffer, seeded from the current query on open; every edit pushes to onChange. */
    val text = mutableStateOf("")
    private var onChange: (String) -> Unit = {}

    /** Given what was typed when the player finishes with [submit], not when the keyboard is closed any other way. */
    private var onDone: ((String) -> Unit)? = null

    /** What is typed is shown as dots (a password). */
    val password = mutableStateOf(false)

    internal val displayText: String
        get() = when {
            text.value.isEmpty() -> placeholder.value
            password.value -> "•".repeat(text.value.length)
            else -> text.value
        }

    /** Empty-buffer hint; caller-set so the same keyboard serves library + settings search. */
    private val placeholder = mutableStateOf("Search games…")

    /** The hint shown while nothing is typed: what the text is for. */
    val hint: String get() = placeholder.value

    // Special keys carry multi-char labels; letter keys are single chars.
    const val SPACE = "space"
    const val BACKSPACE = "⌫"
    const val CLEAR = "clear"
    const val DONE = "done"
    const val SHIFT = "shift"

    /** Switches between the letters and the punctuation page. Only on keyboards opened with punctuation. */
    const val SYMBOLS = "symbols"

    // This keyboard also fills the settings text fields (DEV9 addresses and DNS, host names, the
    // HDD image path, memory card and game names), so it carries the symbols those need: "." for
    // an address or a file name, "/" for a path, ":" "-" "_" for host names and file names. They
    // sit where a physical keyboard puts them where possible (". /" after "m") and fill the short
    // rows, so the grid keeps its five rows and still fits a landscape handheld.
    private val baseRows: List<List<String>> = listOf(
        listOf("1", "2", "3", "4", "5", "6", "7", "8", "9", "0"),
        listOf("q", "w", "e", "r", "t", "y", "u", "i", "o", "p"),
        listOf("a", "s", "d", "f", "g", "h", "j", "k", "l", ":"),
        listOf(SHIFT, "z", "x", "c", "v", "b", "n", "m", ".", "/"),
        listOf("-", "_", SPACE, BACKSPACE, CLEAR, DONE),
    )

    // For free text (a problem report's description), where people write sentences. The letters
    // page gains a key that switches to a page of the punctuation sentences need, in the same five
    // rows; the library search keeps the layout above, which is why this is opt-in per open().
    private val textRows: List<List<String>> = baseRows.dropLast(1) + listOf(listOf(SYMBOLS, "-", "_", SPACE, BACKSPACE, CLEAR, DONE))
    private val symbolRows: List<List<String>> = listOf(
        listOf("1", "2", "3", "4", "5", "6", "7", "8", "9", "0"),
        listOf("'", ",", "?", "!", "(", ")", "@", "#", "+", "="),
        listOf("&", ":", ";", "\"", "%", "*", "/", ".", "-", "_"),
        listOf("[", "]", "{", "}", "<", ">", "~", "|", "\\", "`") + if (com.armsx2.BuildConfig.LINUX) listOf("$") else emptyList(),
        listOf(SYMBOLS, "-", "_", SPACE, BACKSPACE, CLEAR, DONE),
    )

    /** This open() has the punctuation page. */
    private val punctuation = mutableStateOf(false)

    /** The punctuation page is the one showing. */
    private val onSymbols = mutableStateOf(false)

    /** The keys on screen now: the plain grid, or the letters or punctuation page of a text keyboard. */
    val rows: List<List<String>>
        get() = when {
            !punctuation.value -> baseRows
            onSymbols.value -> symbolRows
            else -> textRows
        }

    /** open() switched to the system keyboard for this one entry (touch). Undone by close(). */
    private var systemImeForced = false

    /** Use the Android system IME instead of these on-screen keys. Opt-in: the built-in keyboard
     *  stays the default because it is fully gamepad-navigable, whereas the system IME is not (and
     *  Android IMEs never deliver key events to the emulated PS2 pad at all). Switching here rather
     *  than at each call site means the library search and the rename field both follow the
     *  setting with no changes of their own. */
    private const val SystemImeKey = "ui.useSystemKeyboard"
    val useSystemIme = mutableStateOf(false)

    fun setUseSystemIme(on: Boolean) {
        useSystemIme.value = on
        com.armsx2.runtime.MainActivityRuntime.prefs.edit().putBoolean(SystemImeKey, on).apply()
    }

    /** Load the stored preference into [useSystemIme]. Called from open() and from the Settings
     *  row, which can be composed before the keyboard has ever been opened. */
    fun refreshUseSystemIme(): Boolean {
        useSystemIme.value = runCatching {
            com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean(SystemImeKey, false)
        }.getOrDefault(false)
        return useSystemIme.value
    }

    /**
     * @param onChange given the text after every key: for a search that follows the typing, or a draft
     *   that nothing acts on yet. A field that stores or checks what is typed uses [onDone].
     * @param onDone given the text once, when the player finishes with Done. B and Back give up instead,
     *   and then it is not called.
     * @param punctuation add the page of punctuation sentences need (' , ? ! ( ) @ # + = &). The
     *   library search and the settings fields do not ask for it and keep their grid unchanged.
     * @param systemKeyboard use the system keyboard for this one entry whatever the setting says.
     *   For a touch user typing a sentence, who has no use for a key grid; a controller user gets the grid.
     */
    fun open(
        initial: String,
        onChange: (String) -> Unit = {},
        placeholder: String = "Search games…",
        punctuation: Boolean = false,
        systemKeyboard: Boolean = false,
        password: Boolean = false,
        onDone: ((String) -> Unit)? = null,
    ) {
        text.value = initial
        this.onChange = onChange
        this.onDone = onDone
        this.password.value = password
        this.placeholder.value = placeholder
        this.punctuation.value = punctuation
        onSymbols.value = false
        // Re-read on every open so the preference needs no wiring into app startup, and so a
        // change made in Settings takes effect the next time the keyboard is summoned.
        refreshUseSystemIme()
        systemImeForced = systemKeyboard
        if (systemKeyboard) useSystemIme.value = true
        // PS2 Mode draws these keys in the console's style; the phone's keyboard has no place there.
        if (com.armsx2.BuildConfig.LINUX || com.armsx2.ui.ps2.Ps2Mode.active.value) {
            systemImeForced = true
            useSystemIme.value = false
        }
        row.intValue = 0
        col.intValue = 0
        shifted.value = false
        visible.value = true
    }

    /** Leave without handing the text over: B, Back. */
    fun close() {
        visible.value = false
        if (password.value) text.value = ""
        onChange = {}
        onDone = null
        if (systemImeForced) {
            systemImeForced = false
            refreshUseSystemIme()
        }
    }

    /** Finish: the Done key, or with the system keyboard its action key or A on a controller. */
    fun submit() {
        val done = onDone
        val value = text.value
        close()
        done?.invoke(value)
    }

    fun move(dx: Int, dy: Int) {
        val br = row.intValue; val bc = col.intValue
        if (dy != 0) {
            row.intValue = (row.intValue + dy).coerceIn(0, rows.size - 1)
        }
        // Clamp the column into the (possibly shorter) target row after any move.
        col.intValue = (col.intValue + dx).coerceIn(0, rows[row.intValue].size - 1)
        if (row.intValue != br || col.intValue != bc)
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
    }

    /** Press the currently-highlighted key. */
    fun press() {
        val key = rows[row.intValue].getOrNull(col.intValue) ?: return
        pressKey(key)
    }

    fun pressKey(key: String) {
        // A tick per key (touch or controller); Done gets the confirm blip.
        com.armsx2.MenuSfx.play(if (key == DONE) com.armsx2.MenuSfx.Event.SELECT else com.armsx2.MenuSfx.Event.NAV)
        if (key == SHIFT) { shifted.value = !shifted.value; return }
        if (key == SYMBOLS) {
            onSymbols.value = !onSymbols.value
            // The last row is the same on both pages, so the cursor stays on this key.
            col.intValue = col.intValue.coerceIn(0, rows[row.intValue].size - 1)
            return
        }
        val next = when (key) {
            SPACE -> text.value + " "
            BACKSPACE -> text.value.dropLast(1)
            CLEAR -> ""
            DONE -> { submit(); return }
            else -> text.value + (if (shifted.value) key.uppercase() else key)
        }
        text.value = next
        onChange(next)
    }

    /** Convenience hardware shortcut (e.g. X = backspace) from dispatchKeyEvent. */
    fun backspace() = pressKey(BACKSPACE)

    private fun weightOf(key: String): Float = when (key) {
        SPACE -> 3f
        DONE -> 2f
        BACKSPACE, CLEAR, SHIFT, SYMBOLS -> 1.6f
        else -> 1f
    }

    internal fun glyphOf(key: String): String = when (key) {
        SPACE -> "Space"
        BACKSPACE -> "⌫"
        CLEAR -> "Clear"
        DONE -> "Done"
        SHIFT -> "⇧"
        SYMBOLS -> if (onSymbols.value) "abc" else "#+="
        else -> if (shifted.value) key.uppercase() else key
    }

    @Composable
    fun Overlay(scope: BoxScope) {
        if (!visible.value) return
        if (com.armsx2.ui.ps2.Ps2Mode.active.value) {
            com.armsx2.ui.ps2.Ps2KeyboardOverlay()
            return
        }
        with(scope) {
        // Dim the library behind, and swallow stray taps so they don't hit covers.
        Box(Modifier.matchParentSize().background(Color.Black.copy(alpha = 0.5f)).clickable(enabled = false) {})
        Surface(
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .fillMaxWidth()
                .padding(10.dp),
            shape = RoundedCornerShape(22.dp),
            color = MaterialTheme.colorScheme.surface,
            shadowElevation = 18.dp,
        ) {
            Column(
                Modifier.padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                if (useSystemIme.value) {
                    SystemImeField()
                    return@Column
                }
                Text(
                    text = displayText,
                    color = if (text.value.isEmpty()) MaterialTheme.colorScheme.onSurfaceVariant
                    else MaterialTheme.colorScheme.onSurface,
                    fontSize = 18.sp,
                    maxLines = 1,
                    // Keep the END visible: that is where typing happens, and a long path or
                    // address cut off at the end would leave the new characters off screen.
                    overflow = TextOverflow.StartEllipsis,
                    modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp),
                )
                rows.forEachIndexed { r, keys ->
                    Row(
                        Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(5.dp),
                    ) {
                        keys.forEachIndexed { c, key ->
                            KeyCap(
                                label = glyphOf(key),
                                selected = (row.intValue == r && col.intValue == c) ||
                                    (key == SHIFT && shifted.value),
                                weight = weightOf(key),
                                onClick = {
                                    row.intValue = r
                                    col.intValue = c
                                    pressKey(key)
                                },
                            )
                        }
                    }
                }
            }
        }
        }
    }

    /**
     * The system-IME alternative to the key grid. Rendered INLINE in the library's Box, never in a
     * Dialog: a modal Dialog takes its own focused window and swallows gamepad keys, so it would
     * strand anyone who toggles this on and then reaches for a controller.
     */
    @Composable
    private fun SystemImeField() {
        val focus = remember { FocusRequester() }
        val ime = LocalSoftwareKeyboardController.current
        OutlinedTextField(
            value = text.value,
            onValueChange = {
                // Strip newlines so a multiline IME can't inject them into a search query.
                val next = it.replace("\n", "")
                text.value = next
                onChange(next)
            },
            placeholder = { Text(placeholder.value) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(imeAction = if (onDone != null) ImeAction.Done else ImeAction.Search),
            keyboardActions = KeyboardActions(onAny = { ime?.hide(); submit() }),
            modifier = Modifier.fillMaxWidth().focusRequester(focus),
        )
        // Summon the IME with the field, and make sure it goes away with the overlay — otherwise a
        // dismissed keyboard leaves the system IME covering the library.
        LaunchedEffect(Unit) {
            focus.requestFocus()
            ime?.show()
        }
        DisposableEffect(Unit) { onDispose { ime?.hide() } }
    }

    @Composable
    private fun RowScope.KeyCap(label: String, selected: Boolean, weight: Float, onClick: () -> Unit) {
        Box(
            modifier = Modifier
                .weight(weight)
                .height(52.dp)
                .clip(RoundedCornerShape(11.dp))
                .background(
                    if (selected) MaterialTheme.colorScheme.primary
                    else MaterialTheme.colorScheme.surfaceVariant,
                )
                .clickable(onClick = onClick),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                text = label,
                color = if (selected) MaterialTheme.colorScheme.onPrimary
                else MaterialTheme.colorScheme.onSurface,
                fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                fontSize = if (label.length > 1) 14.sp else 18.sp,
                maxLines = 1,
            )
        }
    }
}
