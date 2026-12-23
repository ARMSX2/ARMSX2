package com.armsx2.ui.common

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.ui.settings.controllerFocusable

/**
 * A yes/no confirmation that a controller can actually drive.
 *
 * Thin content on top of [PadModal] — that file carries the reasoning, including why this is
 * never a Compose `AlertDialog`. Everything this one adds is the card: title, message, and a
 * Cancel/Confirm pair with Cancel pre-focused, so the safe option is the one already under the
 * cursor on a destructive prompt.
 *
 * @param destructive tints Confirm as an error action — for irreversible things like a reset.
 * @param idPrefix distinguishes concurrent prompts' nav ids and layer.
 */
@Composable
fun ConfirmOverlay(
    title: String,
    message: String,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
    confirmLabel: String = str("action.ok"),
    dismissLabel: String = str("action.cancel"),
    destructive: Boolean = false,
    idPrefix: String = "confirm",
) {
    // In PS2 Mode the console's own dialog asks it.
    if (com.armsx2.ui.ps2.ps2Showing()) {
        com.armsx2.ui.ps2.Ps2Confirm(idPrefix, title, message, confirmLabel, dismissLabel, onConfirm, onDismiss)
        return
    }
    val layer = "confirm-overlay:$idPrefix"
    PadModal(
        key = layer,
        onDismiss = onDismiss,
        initialFocusId = "$layer.cancel",
    ) {
        Surface(
            modifier = Modifier
                .padding(24.dp)
                .widthIn(max = 420.dp),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
            tonalElevation = 6.dp,
        ) {
            Column(Modifier.padding(20.dp)) {
                Text(
                    title,
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                )
                Spacer(Modifier.height(8.dp))
                Text(
                    message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                Spacer(Modifier.height(18.dp))
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.End,
                ) {
                    // Cancel first so it is the leftmost / first-focused item — the safe default
                    // for a destructive prompt.
                    ConfirmButton(
                        label = dismissLabel,
                        id = "$layer.cancel",
                        onClick = onDismiss,
                        container = MaterialTheme.colorScheme.surfaceVariant,
                        content = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Spacer(Modifier.width(10.dp))
                    ConfirmButton(
                        label = confirmLabel,
                        id = "$layer.confirm",
                        onClick = onConfirm,
                        container = if (destructive) MaterialTheme.colorScheme.errorContainer
                        else MaterialTheme.colorScheme.primaryContainer,
                        content = if (destructive) MaterialTheme.colorScheme.onErrorContainer
                        else MaterialTheme.colorScheme.onPrimaryContainer,
                    )
                }
            }
        }
    }
}

/** Asks before the touch or controller profile saved as [name] is replaced by the one being saved. */
@Composable
fun ReplaceProfileOverlay(name: String, idPrefix: String, onConfirm: () -> Unit, onDismiss: () -> Unit) = ConfirmOverlay(
    title = str("memcard.import.clash.title").format(name),
    message = str("controls.replaceProfileBody"),
    confirmLabel = str("memcard.import.replace"),
    destructive = true,
    idPrefix = idPrefix,
    onConfirm = onConfirm,
    onDismiss = onDismiss,
)

/**
 * A one-button acknowledgement — an error, a result, an explanation. The other half of the pair
 * with [ConfirmOverlay]: same card, no choice to make.
 *
 * The body scrolls and is height-capped, and the modal declares that scroll state, so a message
 * longer than the panel can be read with the pad's Up/Down once the selection has nowhere left to
 * go. Every window dialog this replaces simply clipped long text with no way to reach the rest.
 *
 * @param idPrefix distinguishes concurrent notices' nav ids and layer.
 */
@Composable
fun NotifyOverlay(
    title: String,
    message: String,
    onDismiss: () -> Unit,
    buttonLabel: String = str("action.ok"),
    idPrefix: String = "notify",
) {
    if (com.armsx2.ui.ps2.ps2Showing()) {
        com.armsx2.ui.ps2.Ps2Notify(idPrefix, title, message, buttonLabel, onDismiss)
        return
    }
    val layer = "notify-overlay:$idPrefix"
    val bodyScroll = rememberScrollState()
    PadModal(
        key = layer,
        onDismiss = onDismiss,
        initialFocusId = "$layer.ok",
        scrollState = bodyScroll,
    ) {
        Surface(
            modifier = Modifier
                .padding(24.dp)
                .widthIn(max = 420.dp),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
            tonalElevation = 6.dp,
        ) {
            Column(Modifier.padding(20.dp)) {
                Text(
                    title,
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                )
                Spacer(Modifier.height(8.dp))
                Text(
                    message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier
                        .heightIn(max = 340.dp)
                        .verticalScroll(bodyScroll),
                )
                Spacer(Modifier.height(18.dp))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                    ConfirmButton(
                        label = buttonLabel,
                        id = "$layer.ok",
                        onClick = onDismiss,
                        container = MaterialTheme.colorScheme.primaryContainer,
                        content = MaterialTheme.colorScheme.onPrimaryContainer,
                    )
                }
            }
        }
    }
}

/**
 * A choice among a few answers, on the same card as [ConfirmOverlay]: [choices] left to right,
 * [focus] the one under the cursor at first (put the safe one there), [primary] tinted as the one
 * the prompt is about. The buttons wrap when a language's labels run long. Back, B or a tap outside
 * is [onDismiss]. In PS2 Mode the console's dialog asks it.
 */
@Composable
fun ChoiceOverlay(
    title: String,
    message: String,
    choices: List<Pair<String, () -> Unit>>,
    onDismiss: () -> Unit,
    idPrefix: String = "choice",
    focus: Int = 0,
    primary: Int = choices.lastIndex,
) {
    if (com.armsx2.ui.ps2.ps2Showing()) {
        com.armsx2.ui.ps2.Ps2Choose(idPrefix, title, message, choices, focus, onDismiss)
        return
    }
    val layer = "choice-overlay:$idPrefix"
    val bodyScroll = rememberScrollState()
    PadModal(
        key = layer,
        onDismiss = onDismiss,
        initialFocusId = "$layer.$focus",
        scrollState = bodyScroll,
    ) {
        Surface(
            modifier = Modifier
                .padding(24.dp)
                .widthIn(max = 420.dp),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
            tonalElevation = 6.dp,
        ) {
            Column(Modifier.padding(20.dp)) {
                Text(
                    title,
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                )
                Spacer(Modifier.height(8.dp))
                Text(
                    message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier
                        .heightIn(max = 340.dp)
                        .verticalScroll(bodyScroll),
                )
                Spacer(Modifier.height(18.dp))
                FlowRow(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp, Alignment.End),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    choices.forEachIndexed { i, (label, action) ->
                        ConfirmButton(
                            label = label,
                            id = "$layer.$i",
                            onClick = action,
                            container = if (i == primary) MaterialTheme.colorScheme.primaryContainer
                            else MaterialTheme.colorScheme.surfaceVariant,
                            content = if (i == primary) MaterialTheme.colorScheme.onPrimaryContainer
                            else MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }
    }
}

/**
 * App-wide confirmation host, for prompts raised from code that has no composition of its own to
 * put a [ConfirmOverlay] in — a click handler deep in a view model, say.
 *
 * Call [ask] from anywhere; [Host] (composed once in WindowImpl) authors the prompt, and the
 * shared modal host renders it.
 */
object GlobalConfirm {
    data class Request(
        val title: String,
        val message: String,
        val confirmLabel: String?,
        val destructive: Boolean,
        val onConfirm: () -> Unit,
        val onDismiss: (() -> Unit)? = null,
    )

    val pending = mutableStateOf<Request?>(null)

    /** [onDismiss] runs when the prompt is answered no: Cancel, B or BACK. */
    fun ask(
        title: String,
        message: String,
        confirmLabel: String? = null,
        destructive: Boolean = false,
        onDismiss: (() -> Unit)? = null,
        onConfirm: () -> Unit,
    ) {
        pending.value = Request(title, message, confirmLabel, destructive, onConfirm, onDismiss)
    }

    fun dismiss() {
        pending.value = null
    }

    @Composable
    fun Host() {
        val request = pending.value ?: return
        ConfirmOverlay(
            title = request.title,
            message = request.message,
            confirmLabel = request.confirmLabel ?: str("action.ok"),
            destructive = request.destructive,
            idPrefix = "global",
            onConfirm = {
                // Clear FIRST: the action may restart the process, and a surviving request would
                // otherwise re-prompt on the next launch.
                pending.value = null
                request.onConfirm()
            },
            onDismiss = {
                pending.value = null
                request.onDismiss?.invoke()
            },
        )
    }
}

@Composable
internal fun ConfirmButton(
    label: String,
    id: String,
    onClick: () -> Unit,
    container: Color,
    content: Color,
) {
    Surface(
        onClick = onClick,
        modifier = Modifier.controllerFocusable(
            controllerId = id,
            shape = RoundedCornerShape(14.dp),
            onConfirm = onClick,
        ),
        shape = RoundedCornerShape(14.dp),
        color = container,
    ) {
        Text(
            label,
            modifier = Modifier.padding(horizontal = 18.dp, vertical = 10.dp),
            style = MaterialTheme.typography.labelLarge,
            color = content,
        )
    }
}
