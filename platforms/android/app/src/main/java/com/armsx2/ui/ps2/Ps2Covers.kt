package com.armsx2.ui.ps2

import android.graphics.Bitmap
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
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
import androidx.compose.ui.graphics.toArgb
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
/** Whether Circle out of the Browser asks first (Browser Settings, on unless turned off). */
object Ps2BrowserLeave {
    private const val KEY = "ps2.browser.askLeave"

    val ask = androidx.compose.runtime.mutableStateOf(runCatching { MainActivityRuntime.prefs.getBoolean(KEY, true) }.getOrDefault(true))

    fun set(on: Boolean) {
        ask.value = on
        MainActivityRuntime.prefs.edit { putBoolean(KEY, on) }
    }
}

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
 * The colour of the Browser's room (and the rooms the in-game menu and a game's detail stand in):
 * the console's own grey, the chosen game's or save's icon colours (as the Icon Museum takes them),
 * a slow cycle through every colour, or one set by its red, green and blue.
 */
object Ps2BrowserColor {
    private const val KEY = "ps2.browserColor"
    private const val KEY_RGB = "ps2.browserColor.rgb"
    const val DEFAULT = 0
    const val DYNAMIC = 1
    const val CYCLE = 2
    const val CUSTOM = 3

    val mode = mutableIntStateOf(runCatching { MainActivityRuntime.prefs.getInt(KEY, DEFAULT) }.getOrDefault(DEFAULT))

    /** The custom colour, 0xRRGGBB. */
    val rgb = mutableIntStateOf(runCatching { MainActivityRuntime.prefs.getInt(KEY_RGB, 0x4A78E6) }.getOrDefault(0x4A78E6))

    fun set(value: Int) {
        mode.intValue = value.coerceIn(DEFAULT, CUSTOM)
        MainActivityRuntime.prefs.edit { putInt(KEY, mode.intValue) }
    }

    /** One channel of the custom colour: [shift] 16 red, 8 green, 0 blue. */
    fun channel(shift: Int): Int = (rgb.intValue shr shift) and 0xFF

    fun setChannel(shift: Int, value: Int) {
        val v = value.coerceIn(0, 255)
        rgb.intValue = (rgb.intValue and (0xFF shl shift).inv()) or (v shl shift)
        MainActivityRuntime.prefs.edit { putInt(KEY_RGB, rgb.intValue) }
    }

    /**
     * Where Color Cycle is at [nanos] (System.nanoTime()'s clock, as a frame's time is), 0..1: once
     * round every hue in 40 seconds, on one clock for every screen, so the second screen's room
     * turns with the menus'.
     */
    fun cycleAt(nanos: Long): Float = ((nanos / 1e9 / 40.0) % 1.0).toFloat().coerceIn(0f, 0.9997f)

    /**
     * The colour Dynamic last lit a room in, 0xRRGGBB (-1 before any): the second screen's room
     * takes it, so it follows the Browser's choice and the running game as the menus do.
     */
    @Volatile var dynamicShown: Int = -1
}

/**
 * The room's colour now, for a room showing [art] (the chosen item, for Dynamic): null for the
 * console's grey. Dynamic eases from one item's colours to the next, keeping the last for an item
 * with no icon; Cycle goes once round every hue in 40 seconds.
 *
 * Given as a State and read where the room is drawn: Color Cycle moves every frame, and read here it
 * made the whole screen that showed it (every icon of the Browser's grid) compose again every frame.
 */
@Composable
internal fun rememberPs2RoomColor(art: Ps2Art?): androidx.compose.runtime.State<Color?> {
    val mode = Ps2BrowserColor.mode.intValue
    val backdrop = if (mode == Ps2BrowserColor.DYNAMIC) rememberPs2Backdrop(art) else null
    // A room made anew (a list opened, or one stepped back to) starts in the colour the last one had,
    // which an item with no icon keeps, never the console's grey for a frame.
    val last = remember { intArrayOf(Ps2BrowserColor.dynamicShown.takeIf { it >= 0 }?.let { it or 0xFF000000.toInt() } ?: 0) }
    if (mode == Ps2BrowserColor.CYCLE) {
        // On the clock itself, never a difference of two reads (a frame's time can be a little
        // before a System.nanoTime() read, and a hue below 0 is refused: it crashed).
        val cycle = produceState(Ps2BrowserColor.cycleAt(System.nanoTime())) {
            while (true) androidx.compose.runtime.withFrameNanos { value = Ps2BrowserColor.cycleAt(it) }
        }
        return remember { androidx.compose.runtime.derivedStateOf<Color?> { Color.hsv((cycle.value * 360f).coerceIn(0f, 359.9f), 0.55f, 1f) } }
    }
    val target: Color? = when (mode) {
        Ps2BrowserColor.CUSTOM -> Color(0xFF000000.toInt() or Ps2BrowserColor.rgb.intValue)
        Ps2BrowserColor.DYNAMIC -> {
            val avg = remember(backdrop) { backdrop?.let { iconColour(it) } }
            if (avg != null) last[0] = avg
            if (last[0] != 0) Color(last[0]) else null
        }
        else -> null
    }
    if (target == null) return NO_ROOM_COLOUR
    if (mode == Ps2BrowserColor.DYNAMIC) {
        val shown = target.toArgb() and 0xFFFFFF
        androidx.compose.runtime.SideEffect { Ps2BrowserColor.dynamicShown = shown }
    }
    // Eased over as it changes.
    return androidx.compose.animation.animateColorAsState(target, tween(400), label = "roomColour")
}

/** The console's grey: no colour of the player's. */
internal val NO_ROOM_COLOUR: androidx.compose.runtime.State<Color?> = androidx.compose.runtime.mutableStateOf(null)

/** An icon's background as one colour at full brightness (its hue and how deep it is), 0xAARRGGBB. */
private fun iconColour(bitmap: ImageBitmap): Int? {
    val px = IntArray(bitmap.width * bitmap.height)
    runCatching { bitmap.readPixels(px) }.getOrElse { return null }
    var r = 0L; var g = 0L; var b = 0L
    for (c in px) { r += (c shr 16) and 0xFF; g += (c shr 8) and 0xFF; b += c and 0xFF }
    val n = px.size.coerceAtLeast(1)
    val ar = r / n; val ag = g / n; val ab = b / n
    val top = maxOf(ar, ag, ab)
    if (top < 8) return null
    // Brought up to full light, so the room keeps the console's brightness in the icon's colour.
    fun up(v: Long) = (v * 255 / top).toInt().coerceIn(0, 255)
    return (0xFF shl 24) or (up(ar) shl 16) or (up(ag) shl 8) or up(ab)
}

/**
 * A game in the Browser: its memory card icon (turning while chosen) when the Browser shows icons and
 * the game has one, else its cover in the style asked for (with no icon, the library's own style),
 * else a disc with its title.
 */
@Composable
internal fun Ps2GameArt(
    game: GameInfo?, serial: String?, title: String, focused: Boolean, modifier: Modifier,
    maxWidth: Int = 200, key: String? = null,
    /** Where a cover (or the disc standing in for one) goes, when not where an icon would. */
    coverModifier: Modifier = modifier,
) {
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
    // A cover of the player's own (the covers folder, by file name, serial or title) first, as the
    // library shows it.
    // Read from the covers folder off the main thread when PS2 Mode starts ([Ps2CustomCovers]); a
    // folder of thousands of files read here held up the Browser's first frame.
    val covers = Ps2CustomCovers.map.value
    val custom = if (game == null || covers == null) null else remember(game.uri, use3d, covers) {
        com.armsx2.CustomCovers.matchIn(covers, game, use3d)?.let { android.net.Uri.fromFile(it).toString() }
    }
    if (custom != null) {
        Ps2Cover(custom, null, title, focused, coverModifier)
        return
    }
    val url = game?.coverUrlAs(use3d)
    if (url == null) {
        Ps2DiscIcon(title, focused, coverModifier)
        return
    }
    Ps2Cover(url, game.discCoverUrlAs(use3d), title, focused, coverModifier)
}

/** The player's own covers (the covers folder), read in the background as they change. */
internal object Ps2CustomCovers {
    val map = androidx.compose.runtime.mutableStateOf<Map<String, java.io.File>?>(null)

    /** Read again whenever covers are set or removed (the library's version count); for PS2 Mode's screen. */
    @Composable
    fun Keep() {
        val context = LocalContext.current
        val version = com.armsx2.CustomCovers.version.value
        androidx.compose.runtime.LaunchedEffect(version) {
            map.value = withContext(Dispatchers.IO) { runCatching { com.armsx2.CustomCovers.cached(context) }.getOrDefault(emptyMap()) }
        }
    }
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
    val generation = MemcardCovers.generation.intValue
    // One already read is there from the first frame: each list of the in-game menu stands in a room
    // of its own, and backing out of one read the icon again, the room the console's blue meanwhile
    // (a blue flash on every step back).
    val cacheKey = key?.let { it to generation }
    val backdrop by produceState(cacheKey?.let { Ps2BackdropCache.get(it) }, cacheKey) {
        if (cacheKey == null) { value = null; return@produceState }
        Ps2BackdropCache.get(cacheKey)?.let { value = it; return@produceState }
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
        }?.also { Ps2BackdropCache.put(cacheKey, it) }
    }
    return backdrop
}

/** Backdrops read (32 x 32 each), by their art and the icons' generation; the last 64. */
private object Ps2BackdropCache {
    private val map = object : LinkedHashMap<Any, ImageBitmap>(64, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<Any, ImageBitmap>?) = size > 64
    }

    @Synchronized fun get(key: Any): ImageBitmap? = map[key]

    @Synchronized fun put(key: Any, value: ImageBitmap) { map[key] = value }
}

/**
 * [backdrop] over the whole screen (past the frame's [margin] on each side), at [alpha], with the
 * Browser's bars above and below.
 */
internal fun DrawScope.ps2Backdrop(backdrop: ImageBitmap, unit: Float, margin: Float, alpha: Float = 1f, vmargin: Float = 0f) {
    if (Ps2InGame.bareNow) return
    val m = margin * unit
    val vm = vmargin * unit
    val w = 640f * unit + 2f * m
    val h = 448f * unit
    drawImage(
        backdrop, srcOffset = IntOffset.Zero, srcSize = IntSize(backdrop.width, backdrop.height),
        dstOffset = IntOffset((-m).toInt(), (-vm).toInt()), dstSize = IntSize(w.toInt() + 1, (h + 2f * vm).toInt() + 1),
        alpha = alpha, filterQuality = androidx.compose.ui.graphics.FilterQuality.Low,
    )
    // The BIOS's bars above and below, but in Full Screen, where the backdrop runs on under them.
    if (Ps2Aspect.full) return
    drawRect(Color.Black, topLeft = Offset(-m, 0f), size = Size(w, 56f * unit))
    drawRect(Color.Black, topLeft = Offset(-m, 392f * unit), size = Size(w, h - 392f * unit))
}
