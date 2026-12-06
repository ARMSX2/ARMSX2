package com.armsx2.ui.common

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import com.armsx2.PlayTime

/** Gold for a set mastered in hardcore, silver for one completed in softcore. */
val MasteredHardcoreColor = Color(0xFFFFC857)
val CompletedSoftcoreColor = Color(0xFFB9C2CC)

/**
 * A game's achievement progress as the library writes it: "🏆 12/40", then "HC" when the count is
 * hardcore and "+3 SC" for what is only earned in softcore. Hardcore and softcore are different
 * accomplishments on RetroAchievements (hardcore forbids save states, cheats and slow motion), so
 * they are never merged into one number: hardcore leads when there is any, being the stricter
 * figure, and softcore is mentioned on its own only when it is ahead. Emits its texts into the
 * caller's row.
 */
@Composable
fun AchievementProgressLabel(p: PlayTime.Progress) {
    val leadHardcore = p.hardcore > 0
    val shown = if (leadHardcore) p.hardcore else p.softcore
    val mastered = if (leadHardcore) p.masteredHardcore else p.masteredSoftcore
    Text(
        "🏆 $shown/${p.total}",
        color = when {
            mastered && leadHardcore -> MasteredHardcoreColor
            mastered -> CompletedSoftcoreColor
            else -> MaterialTheme.colorScheme.onSurfaceVariant
        },
        fontSize = 11.sp,
        maxLines = 1,
    )
    if (leadHardcore) {
        Text("HC", color = MasteredHardcoreColor, fontSize = 9.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
    if (leadHardcore && p.softcore > p.hardcore) {
        Text(
            "+${p.softcore - p.hardcore} SC",
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontSize = 9.sp,
            maxLines = 1,
        )
    }
}
