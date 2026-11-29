package com.armsx2.ui.ps2

import android.content.Context
import android.graphics.SurfaceTexture
import android.media.AudioAttributes
import android.media.MediaMetadataRetriever
import android.media.MediaPlayer
import android.net.Uri
import android.view.Surface
import android.view.TextureView
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.edit
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * PS2 Mode's DVD player: the DVD Video disc stands beside the Audio CD in the Browser and opens to
 * the videos (the videos folder in ARMSX2's data folder and the folders added to it), each by a
 * picture from it; a video plays across the whole screen with a control panel in the console's
 * style over it (the CD Player's buttons, the time, how far in), and the DVD player's Setup (Language,
 * Screen, Custom and Audio, as the console's DVD player has them) is under Triangle.
 */

/** The DVD player's Setup, kept between runs: each setting a choice, as the console's lists them. */
internal object Ps2DvdSettings {
    class Item(val key: String, val label: String, val choices: List<String>, val default: Int) {
        fun get(): Int = runCatching { MainActivityRuntime.prefs.getInt("ps2.dvd.$key", default) }.getOrDefault(default).coerceIn(0, choices.size - 1)
        fun set(v: Int) {
            MainActivityRuntime.prefs.edit { putInt("ps2.dvd.$key", v) }
            changes.intValue++
        }
    }

    class Page(val title: String, val items: List<Item>)

    val changes = mutableIntStateOf(0)

    private val LANGS = listOf("ps2.dvd.lang.en", "ps2.dvd.lang.fr", "ps2.dvd.lang.de", "ps2.dvd.lang.it", "ps2.dvd.lang.es", "ps2.dvd.lang.ja", "ps2.dvd.lang.original")
    private const val OFF = "common.off"
    private const val ON = "common.on"

    val menuLanguage = Item("menuLang", "ps2.dvd.menuLanguage", LANGS.dropLast(1), 0)
    val audioLanguage = Item("audioLang", "ps2.dvd.audioLanguage", LANGS, 6)
    val subtitleLanguage = Item("subLang", "ps2.dvd.subtitleLanguage", listOf(OFF) + LANGS.dropLast(1), 0)
    val tvType = Item("tvType", "ps2.dvd.tvType", listOf("16:9", "ps2.dvd.tv.letterbox", "ps2.dvd.tv.panscan"), 0)
    val dnr = Item("dnr", "DNR", listOf(OFF, "1", "2", "3"), 0)
    val sharpen = Item("sharpen", "ps2.dvd.sharpening", listOf(OFF, "1", "2", "3"), 0)
    val display = Item("display", "ps2.dvd.display", listOf(ON, OFF), 0)
    val progressive = Item("progressive", "ps2.dvd.progressive", listOf(OFF, ON), 0)
    val pauseMode = Item("pauseMode", "ps2.dvd.pauseMode", listOf("setup.aspect.auto", "ps2.dvd.frame"), 0)
    val parental = Item("parental", "ps2.dvd.parental", listOf(OFF, "1", "2", "3", "4", "5", "6", "7", "8"), 0)
    val optical = Item("optical", "ps2.dvd.digitalOut", listOf(ON, OFF), 0)
    val dolby = Item("dolby", "Dolby Digital", listOf("Bitstream", "PCM"), 1)
    val dts = Item("dts", "DTS", listOf(ON, OFF), 1)
    val autoAudio = Item("autoAudio", "ps2.dvd.autoAudio", listOf(ON, OFF), 0)
    val volume = Item("volume", "ps2.dvd.volume", listOf("fixes.opt.normal", "ps2.dvd.volMax"), 0)

    val pages = listOf(
        Page("ps2.dvd.languageSetup", listOf(menuLanguage, audioLanguage, subtitleLanguage)),
        Page("ps2.dvd.screenSetup", listOf(tvType, dnr, sharpen, display, progressive)),
        Page("ps2.dvd.customSetup", listOf(pauseMode, parental)),
        Page("ps2.dvd.audioSetup", listOf(optical, dolby, dts, autoAudio, volume)),
    )

    /** The page of Setup open. */
    val page = mutableIntStateOf(0)

    /** A setting's word: a string key, or a word every language writes alike ("16:9", "DTS"). */
    fun word(s: String): String = if (s.contains('.') && !s.contains(' ') && !s.contains(':')) I18n.get(s) else s

    /** ISO 639 codes for the languages, as a video's tracks name them. */
    val CODES = mapOf(
        "ps2.dvd.lang.en" to setOf("en", "eng"), "ps2.dvd.lang.fr" to setOf("fr", "fra", "fre"), "ps2.dvd.lang.de" to setOf("de", "deu", "ger"),
        "ps2.dvd.lang.it" to setOf("it", "ita"), "ps2.dvd.lang.es" to setOf("es", "spa"), "ps2.dvd.lang.ja" to setOf("ja", "jpn"),
    )
}

/** The DVD Video disc in the Browser: the videos, each by a picture from it. */
@Composable
internal fun ps2DvdVideoNode(controller: Ps2Controller): Ps2Node.Folder {
    val context = LocalContext.current
    val picker = rememberPs2Picker()
    val scope = rememberCoroutineScope()
    val changes = Ps2Media.changes.intValue
    var videos by remember { mutableStateOf<List<Ps2Media.Item>?>(null) }
    LaunchedEffect(changes) {
        videos = withContext(Dispatchers.IO) { runCatching { Ps2Media.scan(context, Ps2Media.Kind.VIDEO) }.getOrDefault(emptyList()) }
    }
    val title = str("ps2.dvd.dvdVideo")
    val addFolder = str("setup.button.addFolder")
    val importVideos = str("ps2.media.importVideos")
    val removeFolder = str("ps2.media.removeFolder")
    val setup = str("games.toolbar.setup")
    val formats = I18n.get("ps2.media.plays").format(Ps2Media.formatList(Ps2Media.Kind.VIDEO))
    val none = str("ps2.dvd.none")
    val loading = str("ps2.cd.loading")
    val added = Ps2Media.folders(Ps2Media.Kind.VIDEO)
    val tools = buildList {
        add(Ps2Option(setup) { Ps2Dvd.openSetup(controller) })
        add(Ps2Option(addFolder) { picker.folder(addFolder) { doc -> Ps2Media.addFolder(Ps2Media.Kind.VIDEO, doc) } })
        add(Ps2Option(importVideos) {
            picker.file(importVideos, Ps2Media.VIDEO) { uri ->
                scope.launch {
                    val p = controller.startProgress(I18n.get("skins.importing"))
                    val ok = withContext(Dispatchers.IO) { Ps2Media.import(context, Ps2Media.Kind.VIDEO, uri) }
                    controller.finish(p)
                    if (!ok) controller.tell(I18n.get("ps2.media.cantImport"))
                }
            }
        })
        if (added.isNotEmpty()) add(Ps2Option(removeFolder) {
            controller.options = Ps2Controller.Options(removeFolder, added.map { id ->
                Ps2Option(Ps2Media.folderName(context, id)) { Ps2Media.removeFolder(Ps2Media.Kind.VIDEO, id) }
            })
        })
    }
    return Ps2Node.Folder("disc.dvd", title, art = Ps2Art.Disc("ICOBDVDD"), layout = Ps2Layout.GRID, tools = tools, footnote = formats) {
        val list = videos ?: return@Folder listOf(Ps2Node.Line("dvd.loading", loading))
        if (list.isEmpty()) listOf(Ps2Node.Line("dvd.none", none))
        else list.mapIndexed { i, item ->
            Ps2Node.Action(
                "video:${item.id}", item.name.substringBeforeLast('.'), sub = item.folder,
                art = Ps2Art.Image("vthumb:${item.id}") { Ps2Dvd.thumbnail(context, item) },
            ) { Ps2Dvd.open(context, controller, list, i) }
        }
    }
}

/** The video playing and its control panel. */
internal object Ps2Dvd {
    enum class Control { PREVIOUS, BACK, FORWARD, NEXT, PLAY, PAUSE, STOP }

    private var list: List<Ps2Media.Item> = emptyList()
    val index = mutableIntStateOf(0)
    val playing = mutableStateOf(false)
    val stopped = mutableStateOf(false)
    val position = mutableLongStateOf(0L)
    val duration = mutableLongStateOf(0L)
    val videoW = mutableIntStateOf(0)
    val videoH = mutableIntStateOf(0)
    /** The panel is up, and when it was last touched (System.nanoTime); it goes after 4 seconds untouched. */
    val panel = mutableStateOf(true)
    val panelAt = mutableLongStateOf(0L)
    val focus = mutableIntStateOf(Control.PLAY.ordinal)
    /** A line the panel shows for a moment (the audio track picked). */
    val notice = mutableStateOf<String?>(null)
    val noticeAt = mutableLongStateOf(0L)

    private var player: MediaPlayer? = null
    private var surface: Surface? = null
    private var appContext: Context? = null
    /** Where the video was when its screen went (the app to the background): it starts there again. */
    private var resumeAt = 0L
    private var resumePaused = false

    val current: Ps2Media.Item? get() = list.getOrNull(index.intValue)

    /** A picture from [item], for its cell: a frame a tenth of the way in. Blocking: IO thread. */
    fun thumbnail(context: Context, item: Ps2Media.Item): android.graphics.Bitmap? = runCatching {
        MediaMetadataRetriever().use { m ->
            if (item.id.startsWith("content:")) m.setDataSource(context, Uri.parse(item.id)) else m.setDataSource(item.id)
            val len = m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull() ?: 0L
            val at = (len * 100L).coerceIn(0L, 60_000_000L)
            val frame = m.getFrameAtTime(at, MediaMetadataRetriever.OPTION_CLOSEST_SYNC) ?: return@use null
            val w = 192; val h = (frame.height * w / frame.width.coerceAtLeast(1)).coerceAtLeast(1)
            android.graphics.Bitmap.createScaledBitmap(frame, w, h, true).also { if (it !== frame) frame.recycle() }
        }
    }.getOrNull()

    /** Plays video [i] of [videos]: its screen opens over the Browser. */
    fun open(context: Context, controller: Ps2Controller, videos: List<Ps2Media.Item>, i: Int) {
        appContext = context.applicationContext
        list = videos
        index.intValue = i
        resumeAt = 0L; resumePaused = false
        stopped.value = false
        showPanel()
        focus.intValue = Control.PLAY.ordinal
        Ps2Music.hold()
        controller.open(Ps2Node.Folder("dvdplay", videos.getOrNull(i)?.name.orEmpty(), layout = Ps2Layout.DVD, onClose = {
            release()
            Ps2Music.play(Ps2Music.Theme.MENU)
        }) { listOf(Ps2Node.Action("dvd.video", "") {}) }, silent = true)
    }

    fun showPanel() {
        panel.value = true
        panelAt.longValue = System.nanoTime()
    }

    private fun say(text: String) {
        notice.value = text
        noticeAt.longValue = System.nanoTime()
        showPanel()
    }

    /** The screen's surface came: the video starts on it. */
    fun attach(s: Surface) {
        surface = s
        start()
    }

    fun detach() {
        if (player != null && !stopped.value) { resumeAt = poll(); resumePaused = !playing.value }
        release()
        surface?.release()
        surface = null
    }

    private fun start() {
        val ctx = appContext ?: return
        val s = surface ?: return
        val item = current ?: return
        release()
        position.longValue = 0L
        duration.longValue = 0L
        val mp = MediaPlayer()
        runCatching {
            mp.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
            if (item.id.startsWith("content:")) mp.setDataSource(ctx, Uri.parse(item.id)) else mp.setDataSource(item.id)
            mp.setSurface(s)
            mp.setOnVideoSizeChangedListener { _, w, h -> videoW.intValue = w; videoH.intValue = h }
            val from = resumeAt; val held = resumePaused
            resumeAt = 0L; resumePaused = false
            mp.setOnPreparedListener {
                duration.longValue = it.duration.toLong()
                applyTracks(it)
                applyVolume(it)
                if (from > 0L) { runCatching { it.seekTo(from, MediaPlayer.SEEK_CLOSEST) }; position.longValue = from }
                if (held) { playing.value = false; showPanel() } else { it.start(); playing.value = true }
            }
            mp.setOnCompletionListener { onFinished() }
            mp.setOnErrorListener { _, _, _ -> playing.value = false; say(I18n.get("ps2.dvd.cantPlay")); true }
            mp.prepareAsync()
        }.onFailure { mp.release(); say(I18n.get("ps2.dvd.cantPlay")); return }
        player = mp
        stopped.value = false
    }

    /** The Setup's languages: the audio track and subtitles in the language asked for, when the video has them. */
    private fun applyTracks(mp: MediaPlayer) {
        val tracks = runCatching { mp.trackInfo }.getOrNull() ?: return
        if (Ps2DvdSettings.autoAudio.get() == 0) {
            val want = Ps2DvdSettings.audioLanguage.choices[Ps2DvdSettings.audioLanguage.get()]
            Ps2DvdSettings.CODES[want]?.let { codes ->
                tracks.indexOfFirst { it.trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO && it.language.lowercase() in codes }
                    .takeIf { it >= 0 }?.let { runCatching { mp.selectTrack(it) } }
            }
        }
        val sub = Ps2DvdSettings.subtitleLanguage.get()
        if (sub > 0) {
            val want = Ps2DvdSettings.subtitleLanguage.choices[sub]
            Ps2DvdSettings.CODES[want]?.let { codes ->
                tracks.indexOfFirst {
                    (it.trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_SUBTITLE || it.trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_TIMEDTEXT) && it.language.lowercase() in codes
                }.takeIf { it >= 0 }?.let { runCatching { mp.selectTrack(it) } }
            }
        }
    }

    /** DVD Volume: Normal leaves headroom, Max plays at full. */
    private fun applyVolume(mp: MediaPlayer) {
        val v = if (Ps2DvdSettings.volume.get() == 1) 1f else 0.8f
        runCatching { mp.setVolume(v, v) }
    }

    private fun onFinished() {
        playing.value = false
        if (index.intValue < list.size - 1) {
            index.intValue++
            start()
        } else {
            stopped.value = true
            showPanel()
        }
    }

    private fun release() {
        player?.let { runCatching { it.stop() }; it.release() }
        player = null
        playing.value = false
    }

    fun poll(): Long {
        val p = player ?: return position.longValue
        if (playing.value) runCatching { position.longValue = p.currentPosition.toLong() }
        return position.longValue
    }

    fun playPause() {
        val p = player
        when {
            p == null || stopped.value -> start()
            playing.value -> { runCatching { p.pause() }; playing.value = false }
            else -> { runCatching { p.start() }; playing.value = true }
        }
        showPanel()
    }

    fun seekBy(ms: Int) {
        val p = player ?: return
        runCatching {
            val to = (p.currentPosition + ms).coerceIn(0, (p.duration - 500).coerceAtLeast(0))
            p.seekTo(to.toLong(), MediaPlayer.SEEK_CLOSEST_SYNC)
            position.longValue = to.toLong()
        }
        showPanel()
    }

    fun step(d: Int) {
        val to = index.intValue + d
        if (to !in list.indices) return
        resumeAt = 0L; resumePaused = false
        index.intValue = to
        start()
        showPanel()
    }

    fun stop() {
        release()
        stopped.value = true
        position.longValue = 0L
        showPanel()
    }

    fun press(c: Control) {
        when (c) {
            Control.PREVIOUS -> if (position.longValue > 3000L) seekBy(-position.longValue.toInt()) else step(-1)
            Control.NEXT -> step(1)
            Control.BACK -> seekBy(-10_000)
            Control.FORWARD -> seekBy(10_000)
            Control.PLAY -> if (!playing.value) playPause()
            Control.PAUSE -> if (playing.value) playPause() else if (!stopped.value) playPause()
            Control.STOP -> stop()
        }
    }

    /** The next audio track the video has, as Triangle's Audio picks it. */
    fun nextAudio() {
        val p = player ?: return
        val tracks = runCatching { p.trackInfo }.getOrNull() ?: return
        val audio = tracks.indices.filter { tracks[it].trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO }
        if (audio.size < 2) { say(I18n.get("ps2.dvd.oneAudio")); return }
        val now = runCatching { p.getSelectedTrack(MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO) }.getOrDefault(audio.first())
        val next = audio[(audio.indexOf(now) + 1) % audio.size]
        runCatching { p.selectTrack(next) }
        val lang = tracks[next].language.takeIf { it.isNotBlank() && it != "und" } ?: "${audio.indexOf(next) + 1}"
        say(I18n.get("ps2.dvd.audioTrack").format(lang))
    }

    /** Subtitles: the next track the video has, then off. */
    fun nextSubtitle() {
        val p = player ?: return
        val tracks = runCatching { p.trackInfo }.getOrNull() ?: return
        val subs = tracks.indices.filter { tracks[it].trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_SUBTITLE || tracks[it].trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_TIMEDTEXT }
        if (subs.isEmpty()) { say(I18n.get("ps2.dvd.noSubtitles")); return }
        val now = runCatching { p.getSelectedTrack(MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_SUBTITLE) }.getOrDefault(-1)
        val at = subs.indexOf(now)
        if (at == subs.size - 1) {
            runCatching { p.deselectTrack(now) }
            say(I18n.get("ps2.dvd.subtitlesOff"))
        } else {
            val next = subs[at + 1]
            runCatching { p.selectTrack(next) }
            val lang = tracks[next].language.takeIf { it.isNotBlank() && it != "und" } ?: "${at + 2}"
            say(I18n.get("ps2.dvd.subtitleTrack").format(lang))
        }
    }

    /** A press on the video's screen. */
    fun handle(controller: Ps2Controller, b: Ps2Button) {
        val up = panel.value
        when (b) {
            Ps2Button.CROSS -> if (up) press(Control.entries[focus.intValue]) else showPanel()
            Ps2Button.CIRCLE -> if (up) panel.value = false else controller.back()
            Ps2Button.LEFT -> if (up) { focus.intValue = (focus.intValue - 1).coerceAtLeast(0); showPanel(); Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR) } else seekBy(-10_000)
            Ps2Button.RIGHT -> if (up) { focus.intValue = (focus.intValue + 1).coerceAtMost(Control.entries.size - 1); showPanel(); Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR) } else seekBy(10_000)
            Ps2Button.UP, Ps2Button.DOWN -> showPanel()
            Ps2Button.START -> playPause()
            Ps2Button.L1 -> step(-1)
            Ps2Button.R1 -> step(1)
            Ps2Button.SQUARE -> if (up) panel.value = false else showPanel()
            Ps2Button.TRIANGLE -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
                controller.options = Ps2Controller.Options(I18n.get("ps2.dvd.dvdVideo"), listOf(
                    Ps2Option(I18n.get("tab.audio")) { nextAudio() },
                    Ps2Option(I18n.get("ps2.dvd.subtitles")) { nextSubtitle() },
                    Ps2Option(I18n.get("ps2.dvd.tvType") + ": " + Ps2DvdSettings.word(Ps2DvdSettings.tvType.choices[Ps2DvdSettings.tvType.get()])) {
                        Ps2DvdSettings.tvType.set((Ps2DvdSettings.tvType.get() + 1) % Ps2DvdSettings.tvType.choices.size)
                    },
                    Ps2Option(I18n.get("games.toolbar.setup")) { openSetup(controller) },
                ))
            }
        }
    }

    /** The DVD player's Setup, as the console's: Language, Screen, Custom and Audio, L1 and R1 between them. */
    fun openSetup(controller: Ps2Controller) {
        Ps2DvdSettings.page.intValue = 0
        controller.open(setupFolder(), silent = false)
    }

    private fun setupFolder(): Ps2Node.Folder = Ps2Node.Folder("dvdsetup", I18n.get("games.toolbar.setup"), layout = Ps2Layout.DVD_SETUP, live = true) {
        Ps2DvdSettings.changes.intValue
        val page = Ps2DvdSettings.pages[Ps2DvdSettings.page.intValue.coerceIn(0, Ps2DvdSettings.pages.size - 1)]
        page.items.map { item ->
            Ps2Node.Setting(
                "dvdset:${item.key}", Ps2DvdSettings.word(item.label),
                Ps2Editor.Choice(item.choices.map { Ps2DvdSettings.word(it) }, { item.get() }, { item.set(it) }),
                value = { Ps2DvdSettings.word(item.choices[item.get()]) },
            )
        }
    }

    /** L1 and R1 in Setup: the page before or after. */
    fun setupPage(d: Int) {
        val to = (Ps2DvdSettings.page.intValue + d).coerceIn(0, Ps2DvdSettings.pages.size - 1)
        if (to == Ps2DvdSettings.page.intValue) return
        Ps2DvdSettings.page.intValue = to
        Ps2Ui.controller.levels.lastOrNull()?.focus = 0
        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
    }
}

/** The video's screen: the picture across the whole screen as Setup's TV Type has it, the panel over it. */
@Composable
internal fun Ps2DvdScreen(font: Ps2ComposeFont) {
    val tv = Ps2DvdSettings.tvType.get().also { Ps2DvdSettings.changes.intValue }
    BoxWithConstraints(Modifier.fillMaxSize().background(Color.Black), contentAlignment = Alignment.Center) {
        val vw = Ps2Dvd.videoW.intValue; val vh = Ps2Dvd.videoH.intValue
        val sw = constraints.maxWidth.toFloat(); val sh = constraints.maxHeight.toFloat()
        val aspect = if (vw > 0 && vh > 0) vw.toFloat() / vh else 16f / 9f
        // The area the picture fills: the whole screen (16:9), or a 4:3 one in its middle.
        val (aw, ah) = if (tv == 0) sw to sh else {
            val w43 = minOf(sw, sh * 4f / 3f); w43 to w43 * 3f / 4f
        }
        // Letter Box and wide fit the whole picture in; Pan Scan fills the 4:3 area, its sides cut.
        val fill = tv == 2
        val (pw, ph) = if ((aw / ah > aspect) xor fill) (ah * aspect) to ah else aw to (aw / aspect)
        val density = LocalDensity.current
        Box(Modifier.size(with(density) { aw.toDp() }, with(density) { ah.toDp() }).clipToBounds(), contentAlignment = Alignment.Center) {
            AndroidView(
                factory = { ctx ->
                    TextureView(ctx).apply {
                        surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                            override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) { Ps2Dvd.attach(Surface(st)) }
                            override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) {}
                            override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean { Ps2Dvd.detach(); return true }
                            override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}
                        }
                    }
                },
                modifier = Modifier.size(with(density) { pw.toDp() }, with(density) { ph.toDp() }),
            )
        }
        Ps2FrameBox { unit, _, _ -> Ps2DvdPanel(font, unit) }
    }
}

/**
 * The control panel over the video, in the console's style: the video's name, the CD Player's
 * buttons (the chosen one's cyan coming and going as the BIOS's does), the time and how far in, on
 * a dark band above the hints. It goes after four seconds untouched; any press brings it back.
 */
@Composable
private fun Ps2DvdPanel(font: Ps2ComposeFont, unit: Float) {
    val c = Ps2Ui.controller
    var now by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(Unit) {
        while (true) withFrameMillis {
            now = System.nanoTime()
            // Untouched for four seconds while the video plays, the panel goes.
            if (Ps2Dvd.panel.value && Ps2Dvd.playing.value && c.options == null && (now - Ps2Dvd.panelAt.longValue) / 1e9f > 4f) Ps2Dvd.panel.value = false
        }
    }
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val buttons = Ps2Assets.cdButtons.value
    val hints = listOf(
        Ps2Hint(Ps2Button.CROSS, str("ps2.enter")),
        Ps2Hint(Ps2Button.CIRCLE, str("action.back")),
        Ps2Hint(Ps2Button.TRIANGLE, str("ps2.dvd.menu")),
    )
    val margin = LocalPs2Margin.current
    Box(Modifier.fillMaxSize().pointerInput(Unit) {
        detectTapGestures { p ->
            val fx = p.x / unit; val fy = p.y / unit
            if (!Ps2Dvd.panel.value) { Ps2Dvd.showPanel(); return@detectTapGestures }
            if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
            val hit = DVD_BUTTONS.indexOfFirst { (x0, w) -> fx in (x0 - 4f)..(x0 + w + 4f) && fy in 330f..372f }
            if (hit >= 0) { Ps2Dvd.focus.intValue = hit; Ps2Dvd.press(Ps2Dvd.Control.entries[hit]); Ps2Dvd.showPanel() } else Ps2Dvd.panel.value = false
        }
    }) {
        Canvas(Modifier.fillMaxSize()) {
            val t = now
            val shown = Ps2Dvd.panel.value
            val notice = Ps2Dvd.notice.value?.takeIf { (t - Ps2Dvd.noticeAt.longValue) / 1e9f < 3f }
            if (notice != null) ps2Text(font, notice, 40f, 70f, unit, Ps2Colors.Text, 0.6f)
            if (!shown) return@Canvas
            // The band: the BIOS's dark under its texts, from the panel's top to the hints.
            drawRect(Color.Black.copy(alpha = 0.62f), Offset(-margin * unit, 300f * unit), Size((640f + 2f * margin) * unit, 148f * unit))
            val item = Ps2Dvd.current
            val name = item?.name?.substringBeforeLast('.').orEmpty()
            val pos = Ps2Dvd.poll(); val len = Ps2Dvd.duration.longValue
            // Setup's Display: the video's name and time on the panel, or only its buttons.
            if (Ps2DvdSettings.display.get() == 0) {
                ps2Text(font, name, 40f, 304f, unit, Color(0xFFDBDB00), fitScale(font, name, 0.6f, 380f))
                ps2TextRight(font, clock(pos) + " / " + clock(len), 600f, 304f, unit, Color(0xFFBFBFBF), 0.6f)
            }
            // How far in.
            val barY = 380f
            drawRect(Color(0xFF3A3A3A), Offset(40f * unit, barY * unit), Size(560f * unit, 4f * unit))
            if (len > 0L) drawRect(Color(0xFF3CDCFF), Offset(40f * unit, barY * unit), Size(560f * unit * (pos.toFloat() / len).coerceIn(0f, 1f), 4f * unit))
            if (buttons != null) {
                val beat = sin(((t - Ps2Dvd.panelAt.longValue) / 1e9f * 59.94f / 69f) * 2f * PI.toFloat() + PI.toFloat() / 2f)
                val active = when {
                    Ps2Dvd.stopped.value -> Ps2Dvd.Control.STOP.ordinal
                    Ps2Dvd.playing.value -> Ps2Dvd.Control.PLAY.ordinal
                    else -> Ps2Dvd.Control.PAUSE.ordinal
                }
                for ((k, b) in DVD_ART.withIndex()) {
                    val (x0, _) = DVD_BUTTONS[k]
                    val bw = b[2] - b[0]; val bh = b[3] - b[1]
                    if (b[0].toInt() + bw.roundToInt() > buttons.width || b[1].toInt() + bh.roundToInt() > buttons.height) continue
                    val y0 = 342f + (27f - bh) / 2f
                    val dst = IntOffset((x0 * unit).roundToInt(), (y0 * unit).roundToInt())
                    val dsz = IntSize((bw * unit).roundToInt(), (bh * unit).roundToInt())
                    val src = IntOffset(b[0].toInt(), b[1].toInt())
                    val ssz = IntSize(bw.roundToInt(), bh.roundToInt())
                    when (k) {
                        Ps2Dvd.focus.intValue -> {
                            val al = (107f + 96f * beat) / 128f
                            drawImage(buttons, src, ssz, dst, dsz, alpha = al.coerceIn(0f, 1f), colorFilter = ColorFilter.tint(Color(0xFF3CDCFF), BlendMode.Modulate))
                            if (al > 1f) drawImage(buttons, src, ssz, dst, dsz, alpha = (al - 1f).coerceIn(0f, 1f), colorFilter = ColorFilter.tint(Color(0xFF3CDCFF), BlendMode.Modulate), blendMode = BlendMode.Plus)
                        }
                        active -> drawImage(buttons, src, ssz, dst, dsz, alpha = 127f / 128f, colorFilter = ColorFilter.tint(Color.White, BlendMode.Modulate))
                        else -> drawImage(buttons, src, ssz, dst, dsz, alpha = 127f / 128f, colorFilter = ColorFilter.tint(Color(0xFF9F9F9F), BlendMode.Modulate))
                    }
                }
            }
            spans = ps2Hints(font, hints, unit)
        }
    }
}

private fun clock(ms: Long): String {
    val s = (ms / 1000L).toInt()
    return if (s >= 3600) "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60) else "%02d:%02d".format(s / 60, s % 60)
}

/** The CD Player's buttons on TEXBCDPB (u0, v0, u1, v1), in the panel's order. */
private val DVD_ART = arrayOf(
    floatArrayOf(0.5f, 27.5f, 41.5f, 54.5f), floatArrayOf(0.5f, 81.5f, 37.5f, 101f), floatArrayOf(0.5f, 101.5f, 37.5f, 121f),
    floatArrayOf(0.5f, 54.5f, 41.5f, 81.5f), floatArrayOf(0.5f, 0.5f, 38.5f, 27.5f), floatArrayOf(41.5f, 27.5f, 64.5f, 54.5f),
    floatArrayOf(38.5f, 0.5f, 62.5f, 26.5f),
)

/** Where each button stands across the panel (its left edge and width), centred as the CD Player spaces them. */
private val DVD_BUTTONS: List<Pair<Float, Float>> = run {
    // The CD Player's own left edges, 290 to 565, moved so the row is centred on the frame.
    val xs = floatArrayOf(290f, 336f, 385f, 425f, 480f, 528f, 565f)
    val shift = 320f - (290f + 589f) / 2f
    xs.indices.map { k -> (xs[k] + shift) to (DVD_ART[k][2] - DVD_ART[k][0]) }
}

/**
 * The DVD player's Setup, as the console's: black, the four pages' marks at the top left (the one
 * open lit), the page's name, its settings in grey with their values beside them, the chosen
 * setting's name in blue, and a setting being changed as its choices in a blue box beside it.
 */
@Composable
internal fun Ps2DvdSetupView(font: Ps2ComposeFont, unit: Float, level: Ps2Controller.Level) {
    val c = Ps2Ui.controller
    val margin = LocalPs2Margin.current
    Ps2DvdSettings.changes.intValue
    val page = Ps2DvdSettings.page.intValue
    val items = level.children
    val focus = level.focus.coerceIn(0, (items.size - 1).coerceAtLeast(0))
    val editing = c.editing
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val hints = listOf(
        Ps2Hint(Ps2Button.CROSS, str("ps2.enter")),
        Ps2Hint(Ps2Button.CIRCLE, str("action.back")),
    )
    Box(Modifier.fillMaxSize().pointerInput(page) {
        detectTapGestures { p ->
            val fx = p.x / unit; val fy = p.y / unit
            if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
            if (fy in 40f..76f && fx in 40f..200f) { Ps2Dvd.setupPage(((fx - 40f) / 40f).toInt() - Ps2DvdSettings.page.intValue); return@detectTapGestures }
            val row = ((fy - 150f) / 36f).toInt()
            if (fy >= 150f && row in items.indices) { if (row == c.levels.last().focus) c.confirm() else c.setFocus(row) }
        }
    }) {
        Canvas(Modifier.fillMaxSize()) {
            drawRect(Color.Black, Offset(-margin * unit, -200f * unit), Size((640f + 2f * margin) * unit, 900f * unit))
            // The pages' marks.
            for (k in 0 until 4) dvdTabMark(k, 56f + k * 40f, 58f, unit, if (k == page) Color(0xFFE0E0E0) else Color(0xFF606060))
            ps2Text(font, I18n.get(Ps2DvdSettings.pages[page].title), 46f, 92f, unit, Color(0xFFE0E0E0), 0.7f)
            for ((i, node) in items.withIndex()) {
                val s = node as? Ps2Node.Setting ?: continue
                val y = 150f + i * 36f
                val chosen = i == focus
                ps2Text(font, s.title, 60f, y, unit, if (chosen) Color(0xFF4898FF) else Color(0xFF9A9A9A), fitScale(font, s.title, 0.62f, 240f))
                if (!(chosen && editing != null)) ps2Text(font, s.value(), 320f, y, unit, Color(0xFFBDBDBD), fitScale(font, s.value(), 0.62f, 260f))
            }
            // A setting being changed: its choices in the blue box beside it.
            val e = editing
            if (e != null) {
                val ed = e.node.editor as? Ps2Editor.Choice
                if (ed != null) {
                    val y0 = 150f + focus * 36f - 4f
                    val h = ed.labels.size * 30f + 12f
                    val w = (ed.labels.maxOf { font.width(it, 0.62f) } + 36f).coerceAtLeast(140f)
                    drawRect(Color(0xFF14146E), Offset(310f * unit, y0 * unit), Size(w * unit, h * unit))
                    drawRect(Color(0xFF4060C0), Offset(310f * unit, y0 * unit), Size(w * unit, h * unit), style = Stroke(1.5f * unit))
                    for ((k, label) in ed.labels.withIndex()) {
                        val ly = y0 + 6f + k * 30f
                        if (k == e.choice) drawRect(Color(0xFF2A3CA8), Offset(314f * unit, (ly - 2f) * unit), Size((w - 8f) * unit, 28f * unit))
                        ps2Text(font, label, 326f, ly, unit, if (k == e.choice) Color.White else Color(0xFFBDBDBD), 0.62f)
                    }
                }
            }
            // L1 and R1 turn the pages, as the console's arrows do.
            ps2Text(font, "L1 / R1", 470f, 58f, unit, Color(0xFF606060), 0.5f)
            spans = ps2Hints(font, hints, unit)
        }
    }
}

/** Setup's page marks: Language (speech), Screen (a set), Custom (a figure), Audio (a speaker). */
private fun DrawScope.dvdTabMark(k: Int, x: Float, y: Float, unit: Float, colour: Color) {
    val s = unit
    when (k) {
        0 -> {
            drawRoundRect(colour, Offset((x - 12f) * s, (y - 9f) * s), Size(24f * s, 15f * s), androidx.compose.ui.geometry.CornerRadius(3f * s), style = Stroke(2f * s))
            val tail = Path().apply { moveTo((x - 6f) * s, (y + 6f) * s); lineTo((x - 9f) * s, (y + 12f) * s); lineTo((x - 1f) * s, (y + 6f) * s) }
            drawPath(tail, colour, style = Stroke(2f * s))
        }
        1 -> {
            drawRect(colour, Offset((x - 13f) * s, (y - 9f) * s), Size(26f * s, 17f * s), style = Stroke(2f * s))
            drawLine(colour, Offset((x - 6f) * s, (y + 12f) * s), Offset((x + 6f) * s, (y + 12f) * s), 2f * s)
        }
        2 -> {
            drawCircle(colour, 4.5f * s, Offset(x * s, (y - 5f) * s), style = Stroke(2f * s))
            val body = Path().apply { moveTo((x - 9f) * s, (y + 11f) * s); quadraticTo(x * s, (y - 4f) * s, (x + 9f) * s, (y + 11f) * s) }
            drawPath(body, colour, style = Stroke(2f * s))
        }
        else -> {
            val sp = Path().apply {
                moveTo((x - 11f) * s, (y - 4f) * s); lineTo((x - 5f) * s, (y - 4f) * s); lineTo((x + 2f) * s, (y - 10f) * s)
                lineTo((x + 2f) * s, (y + 10f) * s); lineTo((x - 5f) * s, (y + 4f) * s); lineTo((x - 11f) * s, (y + 4f) * s); close()
            }
            drawPath(sp, colour, style = Stroke(2f * s))
            drawArc(colour, -45f, 90f, false, Offset((x + 1f) * s, (y - 8f) * s), Size(14f * s, 16f * s), style = Stroke(2f * s))
        }
    }
}
