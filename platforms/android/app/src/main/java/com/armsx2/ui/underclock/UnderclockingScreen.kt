package com.armsx2.ui.underclock

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.widget.Toast
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.runtime.AynClocks
import com.armsx2.runtime.TvMode
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.settings.DescribedActionRow
import com.armsx2.ui.settings.SegmentedRow
import com.armsx2.ui.settings.ToggleRow

internal const val CLUSTERTUNE_URL = "https://github.com/AurelioB/ClusterTune"

/**
 * Underclocking and TV mode, a page of its own in the app drawer, as in ARMSX3. PS2 Mode's System
 * Configuration has the same rows as a category ([UnderclockingTab] feeds its collector), and the
 * in-game quick menu keeps the setting in use now in its On-Screen card.
 */
@Composable
fun UnderclockingScreen(onBack: () -> Unit) {
    Column(Modifier.fillMaxSize()) {
        ArmsTopBar(
            title = str("underclock.title"),
            leading = { RoundAction("←", str("action.back"), onBack) },
        )
        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 12.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Spacer(Modifier.height(4.dp))
            Card(str("underclock.body"))
            UnderclockingTab()
            Spacer(Modifier.height(12.dp))
        }
    }
}

/**
 * The rows. Shown on every device; where the firmware has no clock service they are greyed out,
 * locked, and say why. TV mode works everywhere, so it is never locked.
 */
@Composable
fun UnderclockingTab() {
    val context = LocalContext.current
    val clocks = AynClocks.supported
    val modes = listOf(
        str("underclock.off"), str("underclock.light"), str("underclock.medium"),
        str("underclock.strong"), str("underclock.auto"),
    )
    if (clocks) {
        SegmentedRow(
            label = str("underclock.mode.label"),
            options = modes,
            selectedIndex = AynClocks.mode.intValue,
            description = str("underclock.mode.desc"),
            onChange = { AynClocks.setMode(it) },
        )
        SegmentedRow(
            label = str("underclock.tvMode.label"),
            options = modes,
            selectedIndex = AynClocks.tvMode.intValue,
            description = str("underclock.tvMode.desc"),
            onChange = { AynClocks.setTvMode(it) },
        )
        ToggleRow(
            str("underclock.notices.label"),
            AynClocks.notices.value,
            description = str("underclock.notices.desc"),
        ) { AynClocks.setNotices(it) }
    } else {
        val unsupported = listOf(str("underclock.unsupported"))
        val why = str("underclock.unavailable")
        Box(Modifier.alpha(0.45f)) {
            Column {
                SegmentedRow(str("underclock.mode.label"), unsupported, 0, description = why, onChange = { })
                SegmentedRow(str("underclock.tvMode.label"), unsupported, 0, description = why, onChange = { })
                SegmentedRow(str("underclock.notices.label"), unsupported, 0, description = why, onChange = { })
            }
        }
        Card(why)
    }
    SegmentedRow(
        label = str("tvmode.label"),
        options = listOf(str("common.off"), str("common.on")),
        selectedIndex = if (TvMode.enabled.value) 1 else 0,
        description = str("tvmode.desc"),
        onChange = { TvMode.setEnabled(it == 1) },
    )
    DescribedActionRow("underclock.open", str("underclock.open"), str("underclock.note")) {
        openExternalUrl(context, CLUSTERTUNE_URL)
    }
}

@Composable
private fun Card(text: String) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.4f)),
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp),
        )
    }
}

// Launch and catch the miss, as the drawer opens its links: a resolveActivity() pre-check is
// filtered by package visibility and can read null for a link that would open.
private fun openExternalUrl(context: Context, url: String) {
    try {
        context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    } catch (_: ActivityNotFoundException) {
        Toast.makeText(context, I18n.get("about.openFailed"), Toast.LENGTH_LONG).show()
    }
}
