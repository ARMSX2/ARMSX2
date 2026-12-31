package com.armsx2.ui.common

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import coil.compose.SubcomposeAsyncImage
import coil.request.ImageRequest
import com.armsx2.CoverArtStyle
import com.armsx2.CustomCovers
import com.armsx2.GameInfo
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

internal suspend fun readGameCovers(scan: () -> Map<String, File>): Map<String, File> =
    withContext(Dispatchers.IO) {
        try {
            scan()
        } catch (_: SecurityException) {
            emptyMap()
        }
    }

/** Share one directory scan across the rows of a menu. Null means the scan is still running. */
@Composable
internal fun rememberGameCovers(): Map<String, File>? {
    val context = LocalContext.current
    return key(context, CustomCovers.version.value) {
        produceState<Map<String, File>?>(null) {
            value = readGameCovers { CustomCovers.loadAll(context) }
        }.value
    }
}

@Composable
fun GameCoverArt(game: GameInfo, modifier: Modifier = Modifier, covers: Map<String, File>? = rememberGameCovers()) {
    val context = LocalContext.current
    val clipped = modifier.clip(RoundedCornerShape(14.dp))
    if (covers == null) {
        GameCoverPlaceholder(game.title, game.serial, clipped)
        return
    }
    val use3d = CoverArtStyle.use3d.value
    val customCover = remember(game, covers, use3d) {
        CustomCovers.matchIn(covers, game, use3d)
    }
    // Subscribe to the Cover Region choice so a change re-resolves the URL here too — game.coverUrl
    // hides the dependency inside a plain getter, which Compose cannot see.
    com.armsx2.CoverRegionIndex.region.intValue
    com.armsx2.CoverRegionIndex.perGameGeneration.intValue
    SubcomposeAsyncImage(
        model = ImageRequest.Builder(context)
            .data(customCover ?: game.coverUrl)
            .crossfade(true)
            .build(),
        contentDescription = game.title,
        modifier = clipped,
        contentScale = ContentScale.Crop,
        loading = { GameCoverPlaceholder(game.title, game.serial) },
        error = {
            // Cover Region can point at a release the art repo has no cover for; falling straight
            // to the placeholder would BLANK a cover the user already had (reported for the in-game
            // menu, which uses this component). Retry with this disc's own serial first.
            val discUrl = if (customCover == null) game.discCoverUrl else null
            if (discUrl != null && discUrl != game.coverUrl) {
                SubcomposeAsyncImage(
                    model = discUrl,
                    contentDescription = game.title,
                    modifier = Modifier.fillMaxSize(),
                    contentScale = ContentScale.Crop,
                    loading = { GameCoverPlaceholder(game.title, game.serial) },
                    error = { GameCoverPlaceholder(game.title, game.serial) },
                )
            } else {
                GameCoverPlaceholder(game.title, game.serial)
            }
        },
    )
}

@Composable
fun GameCoverPlaceholder(title: String, serial: String? = null, modifier: Modifier = Modifier) {
    Box(
        modifier
            .fillMaxSize()
            .background(
                Brush.linearGradient(
                    listOf(
                        MaterialTheme.colorScheme.primaryContainer,
                        MaterialTheme.colorScheme.surfaceVariant,
                    ),
                ),
            ),
        contentAlignment = Alignment.Center,
    ) {
        Column(Modifier.padding(10.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.Bold,
                color = MaterialTheme.colorScheme.onPrimaryContainer,
                textAlign = TextAlign.Center,
                maxLines = 4,
                overflow = TextOverflow.Ellipsis,
            )
            if (!serial.isNullOrBlank()) {
                Text(
                    text = serial,
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.68f),
                    textAlign = TextAlign.Center,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}
