package com.armsx2.ui.ps2

import android.graphics.Bitmap
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.core.content.edit
import coil.compose.SubcomposeAsyncImage
import coil.request.ImageRequest
import coil.size.Precision
import com.armsx2.CoverArtStyle
import com.armsx2.GameInfo
import com.armsx2.memcard.MemcardCovers
import com.armsx2.memcard.Ps2IconRenderer
import com.armsx2.runtime.MainActivityRuntime
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * What the Browser shows a game by: its memory card icon (the default, as the console shows saves),
 * or its cover, flat or as a case. A game with no icon to show is shown by its cover either way.
 */
object Ps2BrowserArt {
    private const val KEY = "ps2.browserArt"
    const val ICONS = 0
    const val COVERS_2D = 1
    const val COVERS_3D = 2

    val mode = mutableIntStateOf(runCatching { MainActivityRuntime.prefs.getInt(KEY, ICONS) }.getOrDefault(ICONS))

    fun set(value: Int) {
        mode.intValue = value.coerceIn(ICONS, COVERS_3D)
        MainActivityRuntime.prefs.edit { putInt(KEY, mode.intValue) }
    }
}

/**
 * A game in the Browser: its memory card icon (turning while chosen) when the Browser shows icons and
 * the game has one, else its cover in the style asked for (with no icon, the library's own style),
 * else a disc with its title.
 */
@Composable
internal fun Ps2GameArt(game: GameInfo?, serial: String?, title: String, focused: Boolean, modifier: Modifier, maxWidth: Int = 200, key: String? = null) {
    val mode = Ps2BrowserArt.mode.intValue
    MemcardCovers.generation.intValue
    if (mode == Ps2BrowserArt.ICONS && serial != null && MemcardCovers.coverFor(serial) != null) {
        com.armsx2.ui.home.AnimatedPs2Icon(
            key = key ?: serial,
            load = { MemcardCovers.loadIcon(serial) },
            options = MemcardCovers.COVER_OPTIONS,
            aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
            maxWidth = maxWidth,
            modifier = modifier,
            animate = focused,
        )
        return
    }
    val use3d = when (mode) {
        Ps2BrowserArt.COVERS_2D -> false
        Ps2BrowserArt.COVERS_3D -> true
        else -> CoverArtStyle.use3d.value
    }
    val url = game?.coverUrlAs(use3d)
    if (url == null) {
        Ps2DiscIcon(title, focused, modifier)
        return
    }
    Ps2Cover(url, game.discCoverUrlAs(use3d), title, focused, modifier)
}

/** A cover from the cover repository: [url], else this disc's own [fallback], else a disc with its title. */
@Composable
private fun Ps2Cover(url: String, fallback: String?, title: String, focused: Boolean, modifier: Modifier) {
    val context = LocalContext.current
    // The chosen one stands a little forward, as the chosen icon turns.
    val lift by animateFloatAsState(if (focused) 1.08f else 1f, tween(180), label = "coverLift")
    fun request(data: String) = ImageRequest.Builder(context).data(data).size(360, 500).precision(Precision.INEXACT)
        .allowHardware(true).crossfade(false).build()
    Box(modifier.graphicsLayer { scaleX = lift; scaleY = lift }) {
        SubcomposeAsyncImage(
            model = remember(url) { request(url) },
            contentDescription = title,
            modifier = Modifier.fillMaxSize(),
            contentScale = ContentScale.Fit,
            loading = { Ps2DiscIcon(title, focused, Modifier.fillMaxSize()) },
            error = {
                if (fallback != null && fallback != url) {
                    SubcomposeAsyncImage(
                        model = remember(fallback) { request(fallback) },
                        contentDescription = title,
                        modifier = Modifier.fillMaxSize(),
                        contentScale = ContentScale.Fit,
                        loading = { Ps2DiscIcon(title, focused, Modifier.fillMaxSize()) },
                        error = { Ps2DiscIcon(title, focused, Modifier.fillMaxSize()) },
                    )
                } else {
                    Ps2DiscIcon(title, focused, Modifier.fillMaxSize())
                }
            },
        )
    }
}

/**
 * The backdrop a save's or game's detail stands on, as the console's Browser shows a save: the
 * save's own icon.sys background (its four corner colours over the Browser's dark blue, at the save's
 * opacity), so the screen takes the colours of whatever is shown, as the Icon Museum does. Null for
 * art with no icon: the Browser's own room then.
 */
@Composable
internal fun rememberPs2Backdrop(art: Ps2Art?): ImageBitmap? {
    val key: Any? = when (art) {
        is Ps2Art.Game -> art.game.serial
        is Ps2Art.Save -> "save:${art.ref.card.path}/${art.ref.folder}"
        is Ps2Art.Icon -> art.key
        else -> null
    }
    MemcardCovers.generation.intValue
    val backdrop by produceState<ImageBitmap?>(null, key) {
        if (key == null) { value = null; return@produceState }
        value = withContext(Dispatchers.IO) {
            runCatching {
                val loaded = when (art) {
                    is Ps2Art.Game -> art.game.serial?.takeIf { MemcardCovers.coverFor(it) != null }?.let { MemcardCovers.loadIcon(it) }
                    is Ps2Art.Save -> MemcardCovers.loadForViewer(art.ref)
                    is Ps2Art.Icon -> art.load()
                    else -> null
                }
                val sys = loaded?.sys ?: return@runCatching null
                val px = Ps2IconRenderer.backgroundPixels(sys, 32, 32)
                Bitmap.createBitmap(px, 32, 32, Bitmap.Config.ARGB_8888).asImageBitmap()
            }.getOrNull()
        }
    }
    return backdrop
}

/**
 * [backdrop] over the whole screen (past the frame's [margin] on each side), at [alpha], with the
 * Browser's bars above and below.
 */
internal fun DrawScope.ps2Backdrop(backdrop: ImageBitmap, unit: Float, margin: Float, alpha: Float = 1f) {
    val m = margin * unit
    val w = 640f * unit + 2f * m
    val h = 448f * unit
    drawImage(
        backdrop, srcOffset = IntOffset.Zero, srcSize = IntSize(backdrop.width, backdrop.height),
        dstOffset = IntOffset((-m).toInt(), 0), dstSize = IntSize(w.toInt() + 1, h.toInt() + 1),
        alpha = alpha, filterQuality = androidx.compose.ui.graphics.FilterQuality.Low,
    )
    drawRect(Color.Black, topLeft = Offset(-m, 0f), size = Size(w, 56f * unit))
    drawRect(Color.Black, topLeft = Offset(-m, 392f * unit), size = Size(w, h - 392f * unit))
}
