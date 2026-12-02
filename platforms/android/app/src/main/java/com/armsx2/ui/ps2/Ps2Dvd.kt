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
import androidx.compose.ui.graphics.drawscope.DrawScope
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
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.SupervisorJob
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
 * Screen and Audio, as the console's DVD player has them) is under Triangle. What Android's own player
 * cannot play, FFmpeg's does ([Ps2FFmpeg]).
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

    /** A page of Setup: its name, its mark along the top ([DvdSetupMark]) and its settings. */
    class Page(val title: String, val mark: Int, val items: List<Item>)

    val changes = mutableIntStateOf(0)

    private val LANGS = listOf("ps2.dvd.lang.en", "ps2.dvd.lang.fr", "ps2.dvd.lang.de", "ps2.dvd.lang.it", "ps2.dvd.lang.es", "ps2.dvd.lang.ja", "ps2.dvd.lang.original")
    private const val OFF = "common.off"
    private const val ON = "common.on"

    // The console's Setup has more (Menu and Subtitle Language, DNR, Outline Sharpening, Progressive,
    // Custom Setup's Pause Mode and Parental Control, Digital Out, Dolby Digital, DTS): left out until
    // they do something here.
    val audioLanguage = Item("audioLang", "ps2.dvd.audioLanguage", LANGS, 6)
    val tvType = Item("tvType", "ps2.dvd.tvType", listOf("16:9", "ps2.dvd.tv.letterbox", "ps2.dvd.tv.panscan"), 0)
    val display = Item("display", "ps2.dvd.display", listOf(ON, OFF), 0)
    val autoAudio = Item("autoAudio", "ps2.dvd.autoAudio", listOf(ON, OFF), 0)
    val volume = Item("volume", "ps2.dvd.volume", listOf("fixes.opt.normal", "ps2.dvd.volMax"), 0)

    val pages = listOf(
        Page("ps2.dvd.languageSetup", DvdSetupMark.LANGUAGE, listOf(audioLanguage)),
        Page("ps2.dvd.screenSetup", DvdSetupMark.SCREEN, listOf(tvType, display)),
        Page("ps2.dvd.audioSetup", DvdSetupMark.AUDIO, listOf(autoAudio, volume)),
    )

    /** The page of Setup open. */
    val page = mutableIntStateOf(0)

    /**
     * XMB Mode's Screen Mode, kept for every video: 0 Normal (the picture as Setup's TV Type lays it),
     * 1 Full Screen (stretched across), 2 Zoom (filled, its shape kept, the rest cut off), 3 Original
     * (its own pixels, one to one). Within the area TV Type gives: the whole screen, or a 4:3 one.
     */
    fun screenMode(): Int = runCatching { MainActivityRuntime.prefs.getInt(SCREEN_KEY, 0) }.getOrDefault(0).coerceIn(0, 3)

    fun setScreenMode(v: Int) {
        MainActivityRuntime.prefs.edit { putInt(SCREEN_KEY, v) }
        changes.intValue++
    }

    val SCREEN_MODES = listOf("fixes.opt.normal", "ps2.aspect.full", "ps2.dvd.zoom", "ps2.dvd.original")

    /** XMB Mode's Aspect Ratio, kept for each video: 0 its own (Auto), 1 4:3, 2 16:9, 3 21:9. */
    fun aspect(id: String): Int =
        runCatching { org.json.JSONObject(MainActivityRuntime.prefs.getString(ASPECT_KEY, "{}") ?: "{}").optInt(id) }.getOrDefault(0).coerceIn(0, 3)

    fun setAspect(id: String, v: Int) {
        val o = runCatching { org.json.JSONObject(MainActivityRuntime.prefs.getString(ASPECT_KEY, "{}") ?: "{}") }.getOrDefault(org.json.JSONObject())
        if (v == 0) o.remove(id) else o.put(id, v)
        MainActivityRuntime.prefs.edit { putString(ASPECT_KEY, o.toString()) }
        changes.intValue++
    }

    val ASPECTS = listOf("fixes.opt.auto", "4:3", "16:9", "21:9")
    private const val SCREEN_KEY = "ps2.dvd.screenMode"
    private const val ASPECT_KEY = "ps2.dvd.aspect"

    /** A setting's word: a string key, or a word every language writes alike ("16:9", "DTS"). */
    fun word(s: String): String = if (s.contains('.') && !s.contains(' ') && !s.contains(':')) I18n.get(s) else s

    /** ISO 639 codes for the languages, as a video's tracks name them. */
    val CODES = mapOf(
        "ps2.dvd.lang.en" to setOf("en", "eng"), "ps2.dvd.lang.fr" to setOf("fr", "fra", "fre"), "ps2.dvd.lang.de" to setOf("de", "deu", "ger"),
        "ps2.dvd.lang.it" to setOf("it", "ita"), "ps2.dvd.lang.es" to setOf("es", "spa"), "ps2.dvd.lang.ja" to setOf("ja", "jpn"),
    )
}

/**
 * Where each video was left, kept between runs: it picks up there next time, however short it is or
 * however little was seen (Stop keeps the place too). Only one watched to its end, or all but its last
 * second, starts from the beginning again. (XMB Mode forgets the first ten seconds and the last
 * fifteen, which a clip a few seconds long never got past.)
 */
internal object Ps2DvdResume {
    private const val KEY = "ps2.dvd.resume"

    fun at(id: String): Long =
        runCatching { org.json.JSONObject(MainActivityRuntime.prefs.getString(KEY, "{}") ?: "{}").optLong(id) }.getOrDefault(0L)

    /** A video deleted: nothing to pick up. */
    fun forget(id: String) = save(id, 0L, 0L)

    fun save(id: String, positionMs: Long, durationMs: Long) {
        val o = runCatching { org.json.JSONObject(MainActivityRuntime.prefs.getString(KEY, "{}") ?: "{}") }.getOrDefault(org.json.JSONObject())
        if (positionMs < 1_000L || (durationMs > 0L && positionMs >= durationMs - 1_000L)) o.remove(id) else o.put(id, positionMs)
        // The last 200 videos only.
        val keys = o.keys().asSequence().toList()
        if (keys.size > 200) keys.take(keys.size - 200).forEach { o.remove(it) }
        MainActivityRuntime.prefs.edit { putString(KEY, o.toString()) }
    }
}

/** The DVD Video disc in the Browser: the videos, each by a picture from it. */
@Composable
internal fun ps2DvdVideoNode(controller: Ps2Controller): Ps2Node.Folder {
    val context = LocalContext.current
    remember { MainActivityRuntimeContext.set(context); 0 }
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
    val deleteWord = str("action.delete")
    val cantDelete = str("ps2.media.cantDelete")
    val added = Ps2Media.folders(Ps2Media.Kind.VIDEO)
    // Delete, asked as the console asks before it deletes a save: the video (Import's copy) and where it was left.
    fun deleteVideo(item: Ps2Media.Item) =
        controller.ask("$deleteWord\n${item.name.substringBeforeLast('.')}", yes = deleteWord) {
            scope.launch {
                val ok = withContext(Dispatchers.IO) { Ps2Media.delete(context, Ps2Media.Kind.VIDEO, listOf(item)) }
                if (ok) Ps2DvdResume.forget(item.id) else controller.tell(cantDelete)
            }
        }
    val tools = buildList {
        addAll(Ps2Dvd.shaderOptions(controller))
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
    // Read again each time the disc is opened, so videos copied in meanwhile are there (live: the list
    // follows the reading as it lands).
    return Ps2Node.Folder(
        "disc.dvd", title, art = Ps2Art.Disc("ICOBDVDD"), layout = Ps2Layout.GRID, tools = tools, footnote = formats,
        live = true, onOpen = { Ps2Media.changes.intValue++ },
    ) {
        val list = videos ?: return@Folder listOf(Ps2Node.Line("dvd.loading", loading))
        if (list.isEmpty()) listOf(Ps2Node.Line("dvd.none", none))
        else list.mapIndexed { i, item ->
            // Delete for Import's copies: an added folder's videos are the user's own (Remove Folder takes the folder away).
            Ps2Node.Action(
                "video:${item.id}", item.name.substringBeforeLast('.'), sub = item.folder,
                options = if (item.owned) listOf(Ps2Option(deleteWord) { deleteVideo(item) }) else emptyList(),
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
    private var texture: SurfaceTexture? = null
    private var appContext: Context? = null

    /**
     * FFmpeg's player while it plays the video ([Ps2FFmpeg]), for what Android's own cannot: with the
     * screen's surface it writes on itself ([surface], null when it writes into a shader [stage]). A
     * surface written with the CPU stays tied to its writer until the surface itself goes, so whatever
     * draws after gets a new one.
     */
    private class Ff(val player: Ps2FFmpeg.Player, val surface: Surface?, val stage: Ps2VideoShader.Stage?)
    private var ff: Ff? = null
    /** Whether Android's own player plays each video, by id, once found out (that reads the file). */
    private val playsOnAndroid = HashMap<String, Boolean>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)

    /** RetroArch Shaders on the video: a .slangp, or "" for none; kept for every video. */
    val shader = mutableStateOf(runCatching { MainActivityRuntime.prefs.getString(SHADER_KEY, "") }.getOrNull().orEmpty())
    private const val SHADER_KEY = "ps2.dvd.shader"
    /** The shader would not start or run on this phone: the video plays without it until another is picked. */
    private var shaderFailed = false

    /**
     * The shader's stage while one draws the video ([Ps2VideoShader]), and the writers still letting go
     * of the screen's surface (stages, FFmpeg's players, and one of those opening): the surface takes
     * one writer at a time, so a new one waits until they have.
     */
    private var stage: Ps2VideoShader.Stage? = null
    private var closing = 0
    private val onceFreeQueue = ArrayList<() -> Unit>()
    private var starts = 0
    /** Where the video was when its screen went (the app to the background): it starts there again. */
    private var resumeAt = 0L
    private var resumePaused = false

    val current: Ps2Media.Item? get() = list.getOrNull(index.intValue)

    /** A picture from [item], for its cell: a frame a tenth of the way in, FFmpeg's for what Android cannot read. Blocking: IO thread. */
    fun thumbnail(context: Context, item: Ps2Media.Item): android.graphics.Bitmap? =
        (if (Ps2Media.ffmpegOnly(item.name)) null else androidThumbnail(context, item))
            ?: if (Ps2FFmpeg.available) Ps2Media.withPath(context, item.id) { Ps2FFmpeg.thumbnail(it, 192) } else null

    private fun androidThumbnail(context: Context, item: Ps2Media.Item): android.graphics.Bitmap? = runCatching {
        withRetriever { m ->
            if (item.id.startsWith("content:")) m.setDataSource(context, Uri.parse(item.id)) else m.setDataSource(item.id)
            val len = m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull() ?: 0L
            val at = (len * 100L).coerceIn(0L, 60_000_000L)
            val frame = m.getFrameAtTime(at, MediaMetadataRetriever.OPTION_CLOSEST_SYNC) ?: return@withRetriever null
            val w = 192; val h = (frame.height * w / frame.width.coerceAtLeast(1)).coerceAtLeast(1)
            android.graphics.Bitmap.createScaledBitmap(frame, w, h, true).also { if (it !== frame) frame.recycle() }
        }
    }.getOrNull()

    /** Plays video [i] of [videos]: its screen opens over the Browser. */
    fun open(context: Context, controller: Ps2Controller, videos: List<Ps2Media.Item>, i: Int) {
        appContext = context.applicationContext
        list = videos
        index.intValue = i
        resumePaused = false
        stopped.value = false
        showPanel()
        focus.intValue = Control.PLAY.ordinal
        pickUp()
        Ps2Music.hold()
        controller.open(Ps2Node.Folder("dvdplay", videos.getOrNull(i)?.name.orEmpty(), layout = Ps2Layout.DVD, onClose = {
            rememberPlace()
            release()
            Ps2Music.play(Ps2Music.Theme.MENU)
        }) { listOf(Ps2Node.Action("dvd.video", "") {}) }, silent = true)
    }

    fun showPanel() {
        panel.value = true
        panelAt.longValue = System.nanoTime()
    }

    /** The video on now starts where it was left last time (Ps2DvdResume), and says so. */
    private fun pickUp() {
        resumeAt = current?.let { Ps2DvdResume.at(it.id) } ?: 0L
        if (resumeAt > 0L) say(I18n.get("action.resume") + " " + clock(resumeAt))
    }

    /** Where the video is, kept for next time. */
    private fun rememberPlace() {
        val item = current ?: return
        if ((player != null || ff != null) && !stopped.value) Ps2DvdResume.save(item.id, poll(), duration.longValue)
    }

    /** When the place was last kept while playing (System.nanoTime): every ten seconds, so a closed app loses little. */
    private var keptAt = 0L

    /** Play from Beginning: the video from its start, its place forgotten. */
    private fun fromBeginning() {
        current?.let { Ps2DvdResume.save(it.id, 0L, 0L) }
        if (stopped.value || (player == null && ff == null)) {
            resumeAt = 0L; resumePaused = false
            start()
        } else seekBy(-poll().toInt())
    }

    private fun say(text: String) {
        notice.value = text
        noticeAt.longValue = System.nanoTime()
        showPanel()
    }

    /** The screen's surface came: the video starts on it. */
    fun attach(st: SurfaceTexture) {
        texture = st
        surface = Surface(st)
        start()
    }

    /**
     * The screen's surface is going: the video stops where it is (and starts there again when it
     * comes back). True when the texture may go at once; false while a shader stage still draws on
     * it, and it is released once the stage has let go.
     */
    fun detach(st: SurfaceTexture): Boolean {
        if ((player != null || ff != null) && !stopped.value) {
            resumeAt = poll(); resumePaused = !playing.value
            current?.let { Ps2DvdResume.save(it.id, resumeAt, duration.longValue) }
        }
        val s = surface
        surface = null
        texture = null
        releasePlayer()
        val held = stage != null || closing > 0
        closeStage()
        if (!held) { s?.release(); return true }
        onceFree { s?.release(); st.release() }
        return false
    }

    /** Through RetroArch Shaders' [path] (or none, ""): the video starts again where it is, through it. */
    fun setShader(path: String) {
        shaderFailed = false
        if (path == shader.value) return
        shader.value = path
        MainActivityRuntime.prefs.edit { putString(SHADER_KEY, path) }
        if ((player != null || ff != null) && !stopped.value) { resumeAt = poll(); resumePaused = !playing.value; start() }
    }

    private fun closeStage() {
        val st = stage ?: return
        stage = null
        closing++
        st.close { letGo() }
    }

    /**
     * FFmpeg's player stopped and let go: then its stage, whose input it wrote into; and the screen's
     * surface it wrote on with the CPU is made anew for whatever draws next.
     */
    private fun closeFf(f: Ff) {
        closing++
        f.player.close {
            if (f.stage != null) {
                if (stage === f.stage) stage = null
                closing++
                f.stage.close { letGo() }
            }
            val old = f.surface
            val t = texture
            if (old != null && t != null && surface === old) {
                surface = Surface(t)
                old.release()
            }
            letGo()
        }
    }

    /** A writer has let go of the screen's surface: once none holds it, what waited goes on. */
    private fun letGo() {
        closing--
        if (closing > 0) return
        val waiting = onceFreeQueue.toList()
        onceFreeQueue.clear()
        waiting.forEach { it() }
    }

    /** [f] once no closing writer holds the screen's surface. */
    private fun onceFree(f: () -> Unit) {
        if (closing == 0) f() else onceFreeQueue += f
    }

    /** The shader stage would not run: on without it from where the video is. */
    fun shaderBroke() {
        if (stage == null) return
        shaderFailed = true
        say(I18n.get("ps2.dvd.shaderFailed"))
        if (player != null || ff != null) { resumeAt = poll(); resumePaused = !playing.value; start() }
    }

    /** True while a shader stage draws the video and has stopped being able to. */
    fun stageFailed(): Boolean = stage?.failed == true

    private fun start() {
        val ctx = appContext ?: return
        if (surface == null) return
        val item = current ?: return
        releasePlayer()
        // The decoder is off the stage now; the stage lets go of the screen before the next one starts.
        closeStage()
        val token = ++starts
        // The surface as it is then: FFmpeg's player letting go of it leaves a new one.
        onceFree { if (token == starts) surface?.let { begin(ctx, it, item, token) } }
    }

    /** Which player: Android's for what the phone decodes, else FFmpeg's; found out once a video, off the main thread. */
    private fun begin(ctx: Context, s: Surface, item: Ps2Media.Item, token: Int) {
        position.longValue = 0L
        duration.longValue = 0L
        stopped.value = false
        if (!Ps2FFmpeg.available) return beginAndroid(ctx, s, item)
        playsOnAndroid[item.id]?.let { return if (it) beginAndroid(ctx, s, item) else beginFfmpeg(ctx, s, item, token) }
        scope.launch {
            val android = withContext(Dispatchers.IO) { Ps2Media.androidPlays(ctx, item) }
            playsOnAndroid[item.id] = android
            if (token != starts) return@launch
            val now = surface ?: return@launch
            if (android) beginAndroid(ctx, now, item) else beginFfmpeg(ctx, now, item, token)
        }
    }

    private fun beginAndroid(ctx: Context, s: Surface, item: Ps2Media.Item) {
        val mp = MediaPlayer()
        // Where to start, until it is taken: a start that fails hands it on to FFmpeg's player.
        var from = resumeAt
        var held = resumePaused
        var prepared = false
        runCatching {
            mp.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
            if (item.id.startsWith("content:")) mp.setDataSource(ctx, Uri.parse(item.id)) else mp.setDataSource(item.id)
            mp.setOnVideoSizeChangedListener { _, w, h -> videoW.intValue = w; videoH.intValue = h }
            from = resumeAt; held = resumePaused
            resumeAt = 0L; resumePaused = false
            mp.setOnPreparedListener {
                prepared = true
                duration.longValue = it.duration.toLong()
                // Through the shader when one is picked: its stage opens at the video's size onto the
                // screen, and the decoder writes into the stage; else straight onto the screen.
                var out = s
                val preset = shader.value
                if (preset.isNotBlank() && !shaderFailed && Ps2VideoShader.available && it.videoWidth > 0 && it.videoHeight > 0) {
                    val params = runCatching { com.armsx2.config.ConfigStore.loadGlobal().graphics.shaderChainParams[preset] }.getOrNull() ?: emptyMap()
                    val opened = Ps2VideoShader.open(s, preset, params, it.videoWidth, it.videoHeight)
                    if (opened != null) {
                        opened.rotation(rotationOf(ctx, item))
                        stage = opened
                        out = opened.input
                    } else {
                        shaderFailed = true
                        say(I18n.get("ps2.dvd.shaderFailed"))
                    }
                }
                runCatching { it.setSurface(out) }
                applyTracks(it)
                applyVolume(it)
                if (from > 0L) { runCatching { it.seekTo(from, MediaPlayer.SEEK_CLOSEST) }; position.longValue = from }
                if (held) { playing.value = false; showPanel() } else { it.start(); playing.value = true }
            }
            mp.setOnCompletionListener { onFinished() }
            mp.setOnErrorListener { _, _, _ ->
                if (Ps2FFmpeg.available && player === mp) {
                    // Android's own player could not after all: FFmpeg's turn, from where it was.
                    playsOnAndroid[item.id] = false
                    resumeAt = if (prepared) poll() else from
                    resumePaused = if (prepared) !playing.value else held
                    start()
                } else {
                    playing.value = false
                    say(I18n.get("ps2.dvd.cantPlay"))
                }
                true
            }
            mp.prepareAsync()
        }.onFailure {
            mp.release()
            if (Ps2FFmpeg.available) {
                playsOnAndroid[item.id] = false
                resumeAt = from; resumePaused = held
                start()
            } else say(I18n.get("ps2.dvd.cantPlay"))
            return
        }
        player = mp
    }

    /**
     * [item] in FFmpeg's player: through the shader's stage when one is picked (it writes RGBA into the
     * stage's input), else straight onto the screen. Opened off the main thread, as it reads the file.
     */
    private fun beginFfmpeg(ctx: Context, s: Surface, item: Ps2Media.Item, token: Int) {
        val from = resumeAt; val held = resumePaused
        resumeAt = 0L; resumePaused = false
        var out = s
        var opened: Ps2VideoShader.Stage? = null
        val preset = shader.value
        if (preset.isNotBlank() && !shaderFailed && Ps2VideoShader.available) {
            val params = runCatching { com.armsx2.config.ConfigStore.loadGlobal().graphics.shaderChainParams[preset] }.getOrNull() ?: emptyMap()
            opened = Ps2VideoShader.open(s, preset, params, 0, 0, rgba = true)
            if (opened != null) out = opened.input
            else {
                shaderFailed = true
                say(I18n.get("ps2.dvd.shaderFailed"))
            }
        }
        val languages = languages()
        // Opening holds the screen's surface like a writer: one leaving meanwhile waits for it.
        closing++
        scope.launch {
            // Not cancellable: a player opened as the video is left must still come back to be closed.
            val p = withContext(Dispatchers.IO + NonCancellable) {
                Ps2Media.withPath(ctx, item.id) { Ps2FFmpeg.open(it, out, from, languages) }
            }
            val f = p?.let { Ff(it, if (out === s) s else null, opened) }
            when {
                f == null -> {
                    if (opened != null) {
                        closing++
                        opened.close { letGo() }
                    }
                    if (token == starts) {
                        playing.value = false
                        say(I18n.get("ps2.dvd.cantPlay"))
                    }
                }
                // Left, or another video started, while it opened.
                token != starts || surface !== s -> closeFf(f)
                else -> {
                    ff = f
                    if (opened != null) stage = opened
                    duration.longValue = f.player.duration
                    val w = f.player.width; val h = f.player.height
                    if (w > 0 && h > 0) { videoW.intValue = w; videoH.intValue = h }
                    applyVolume(f.player)
                    position.longValue = from
                    if (held) {
                        f.player.pause()
                        playing.value = false
                        showPanel()
                    } else playing.value = true
                }
            }
            letGo()
        }
    }

    /** Setup's Audio Language as ISO 639 codes, for FFmpeg's pick of the sound; "" leaves it to the film. */
    private fun languages(): String {
        if (Ps2DvdSettings.autoAudio.get() != 0) return ""
        val want = Ps2DvdSettings.audioLanguage.choices[Ps2DvdSettings.audioLanguage.get()]
        return Ps2DvdSettings.CODES[want]?.joinToString(",").orEmpty()
    }

    /** Each frame while the video's screen is up: FFmpeg's player at the film's end, or its file gone. */
    fun tick() {
        val now = System.nanoTime()
        if (playing.value && now - keptAt > 10_000_000_000L) {
            keptAt = now
            rememberPlace()
        }
        val f = ff ?: return
        when (f.player.state) {
            Ps2FFmpeg.Player.State.ENDED -> {
                releasePlayer()
                onFinished()
            }
            Ps2FFmpeg.Player.State.FAILED -> {
                releasePlayer()
                stopped.value = true
                say(I18n.get("ps2.dvd.cantPlay"))
            }
            else -> {}
        }
    }

    /** The Setup's Audio Language: the audio track in that language, when the video has one. */
    private fun applyTracks(mp: MediaPlayer) {
        val tracks = runCatching { mp.trackInfo }.getOrNull() ?: return
        if (Ps2DvdSettings.autoAudio.get() == 0) {
            val want = Ps2DvdSettings.audioLanguage.choices[Ps2DvdSettings.audioLanguage.get()]
            Ps2DvdSettings.CODES[want]?.let { codes ->
                tracks.indexOfFirst { it.trackType == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO && it.language.lowercase() in codes }
                    .takeIf { it >= 0 }?.let { runCatching { mp.selectTrack(it) } }
            }
        }
    }

    /** DVD Volume: Normal leaves headroom, Max plays at full. */
    private fun applyVolume(mp: MediaPlayer) {
        val v = if (Ps2DvdSettings.volume.get() == 1) 1f else 0.8f
        runCatching { mp.setVolume(v, v) }
    }

    private fun applyVolume(p: Ps2FFmpeg.Player) {
        p.volume(if (Ps2DvdSettings.volume.get() == 1) 100 else 80)
    }

    private fun onFinished() {
        playing.value = false
        // Watched to its end: from the beginning next time.
        current?.let { Ps2DvdResume.save(it.id, 0L, 0L) }
        if (index.intValue < list.size - 1) {
            index.intValue++
            resumePaused = false
            pickUp()
            start()
        } else {
            stopped.value = true
            showPanel()
        }
    }

    private fun releasePlayer() {
        // A start still finding out its player, or opening FFmpeg's, was for what played before.
        starts++
        player?.let { runCatching { it.stop() }; it.release() }
        player = null
        ff?.let { f ->
            ff = null
            // Its stage closes after it, not beside it.
            if (f.stage != null && stage === f.stage) stage = null
            closeFf(f)
        }
        playing.value = false
    }

    /** The player and its shader stage stop. */
    private fun release() {
        releasePlayer()
        closeStage()
    }

    /** The turn a video's frames need to stand upright (its rotation tag), in degrees. */
    private fun rotationOf(context: Context, item: Ps2Media.Item): Int = runCatching {
        withRetriever { m ->
            if (item.id.startsWith("content:")) m.setDataSource(context, Uri.parse(item.id)) else m.setDataSource(item.id)
            m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION)?.toIntOrNull() ?: 0
        }
    }.getOrDefault(0)

    fun poll(): Long {
        ff?.let { f ->
            if (playing.value) position.longValue = f.player.position
            return position.longValue
        }
        val p = player ?: return position.longValue
        if (playing.value) runCatching { position.longValue = p.currentPosition.toLong() }
        return position.longValue
    }

    fun playPause() {
        val p = player
        val f = ff
        when {
            stopped.value || (p == null && f == null) -> {
                if (stopped.value) { resumePaused = false; pickUp() }
                start()
            }
            f != null -> if (playing.value) { f.player.pause(); playing.value = false } else { f.player.play(); playing.value = true }
            playing.value -> { runCatching { p?.pause() }; playing.value = false }
            else -> { runCatching { p?.start() }; playing.value = true }
        }
        showPanel()
    }

    fun seekBy(ms: Int) {
        ff?.let { f ->
            val to = (poll() + ms).coerceIn(0L, (duration.longValue - 500L).coerceAtLeast(0L))
            f.player.seek(to)
            position.longValue = to
            showPanel()
            return
        }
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
        rememberPlace()
        resumePaused = false
        index.intValue = to
        pickUp()
        start()
        showPanel()
    }

    fun stop() {
        // Stopped where it is, as a DVD player's Stop keeps the place: Play, or opening it again,
        // picks up there (Play from Beginning starts it over).
        rememberPlace()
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



    /** A press on the video's screen. */
    fun handle(controller: Ps2Controller, b: Ps2Button) {
        val up = panel.value
        when (b) {
            Ps2Button.CROSS -> if (up) press(Control.entries[focus.intValue]) else showPanel()
            Ps2Button.CIRCLE -> controller.back()
            Ps2Button.LEFT -> if (up) { focus.intValue = (focus.intValue - 1).coerceAtLeast(0); showPanel(); Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR) } else seekBy(-10_000)
            Ps2Button.RIGHT -> if (up) { focus.intValue = (focus.intValue + 1).coerceAtMost(Control.entries.size - 1); showPanel(); Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR) } else seekBy(10_000)
            Ps2Button.UP, Ps2Button.DOWN -> showPanel()
            Ps2Button.START -> playPause()
            Ps2Button.L1 -> step(-1)
            Ps2Button.R1 -> step(1)
            Ps2Button.SQUARE -> if (up) panel.value = false else showPanel()
            Ps2Button.TRIANGLE -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
                // XMB Mode's Screen Mode and Aspect Ratio, each pick the next one (TV Type stays in Setup).
                val mode = Ps2DvdSettings.screenMode()
                val id = current?.id
                val aspect = id?.let { Ps2DvdSettings.aspect(it) } ?: 0
                val modeWord = I18n.get("ps2.dvd.screenMode")
                val aspectWord = I18n.get("ps2.aspect")
                controller.options = Ps2Controller.Options(I18n.get("ps2.dvd.dvdVideo"), shaderOptions(controller) + listOfNotNull(
                    Ps2Option(modeWord + ": " + Ps2DvdSettings.word(Ps2DvdSettings.SCREEN_MODES[mode])) {
                        val next = (mode + 1) % Ps2DvdSettings.SCREEN_MODES.size
                        Ps2DvdSettings.setScreenMode(next)
                        say(modeWord + ": " + Ps2DvdSettings.word(Ps2DvdSettings.SCREEN_MODES[next]))
                    },
                    id?.let {
                        Ps2Option(aspectWord + ": " + Ps2DvdSettings.word(Ps2DvdSettings.ASPECTS[aspect])) {
                            val next = (aspect + 1) % Ps2DvdSettings.ASPECTS.size
                            Ps2DvdSettings.setAspect(it, next)
                            say(aspectWord + ": " + Ps2DvdSettings.word(Ps2DvdSettings.ASPECTS[next]))
                        }
                    },
                    Ps2Option(I18n.get("ps2.dvd.fromBeginning")) { fromBeginning() },
                    Ps2Option(I18n.get("games.toolbar.setup")) { openSetup(controller) },
                ))
            }
        }
    }

    /** RetroArch Shaders, where this build has them: the preset on the video, and its list to pick from. */
    fun shaderOptions(controller: Ps2Controller): List<Ps2Option> {
        if (!Ps2VideoShader.available) return emptyList()
        val name = shader.value.takeIf { it.isNotBlank() }?.let { java.io.File(it).nameWithoutExtension } ?: I18n.get("renderer.shaderChain.preset.none")
        return listOf(Ps2Option(I18n.get("renderer.shaderChain.label") + ": " + name) { openShaders(controller) })
    }

    /** The presets to pick from; a pick goes back to where the list was opened from. */
    private fun openShaders(controller: Ps2Controller) {
        val ctx = appContext ?: MainActivityRuntimeContext.get() ?: return
        val depth = controller.levels.size
        controller.open(com.armsx2.ui.common.Ps2ShaderBrowser.node(ctx, "dvd.shaders", { shader.value }) { path ->
            setShader(path)
            controller.closeTo(depth)
        })
    }

    /** The DVD player's Setup, as the console's: its pages, L1 and R1 between them. */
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
    val mode = Ps2DvdSettings.screenMode()
    val aspectMode = Ps2Dvd.current?.let { Ps2DvdSettings.aspect(it.id) } ?: 0
    BoxWithConstraints(Modifier.fillMaxSize().background(Color.Black), contentAlignment = Alignment.Center) {
        val vw = Ps2Dvd.videoW.intValue; val vh = Ps2Dvd.videoH.intValue
        val sw = constraints.maxWidth.toFloat(); val sh = constraints.maxHeight.toFloat()
        // The picture's shape: its own, or the Aspect Ratio set for it.
        val aspect = when (aspectMode) {
            1 -> 4f / 3f
            2 -> 16f / 9f
            3 -> 21f / 9f
            else -> if (vw > 0 && vh > 0) vw.toFloat() / vh else 16f / 9f
        }
        // The area the picture fills: the whole screen (16:9), or a 4:3 one in its middle.
        val (aw, ah) = if (tv == 0) sw to sh else {
            val w43 = minOf(sw, sh * 4f / 3f); w43 to w43 * 3f / 4f
        }
        fun fit() = if (aw / ah > aspect) (ah * aspect) to ah else aw to (aw / aspect)
        fun fill() = if (aw / ah > aspect) aw to (aw / aspect) else (ah * aspect) to ah
        // Normal: as TV Type lays it (Letter Box and wide fit the whole picture in, Pan Scan fills the
        // 4:3 area, its sides cut); Full Screen stretches it across; Zoom fills, its shape kept, the
        // rest cut off; Original shows its own pixels one to one.
        val (pw, ph) = when (mode) {
            1 -> aw to ah
            2 -> fill()
            3 -> if (vh > 0) (vh * aspect) to vh.toFloat() else fit()
            else -> if (tv == 2) fill() else fit()
        }
        val density = LocalDensity.current
        Box(Modifier.size(with(density) { aw.toDp() }, with(density) { ah.toDp() }).clipToBounds(), contentAlignment = Alignment.Center) {
            AndroidView(
                factory = { ctx ->
                    TextureView(ctx).apply {
                        // Drawn over the screen's black rather than copied in: a shader's last pass may
                        // leave its alpha unwritten (koko-aio's does), and a copied alpha of 0 shows on
                        // the screen but comes out black in a screenshot. (As ARMSX3's XMB Mode has it.)
                        isOpaque = false
                        surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                            override fun onSurfaceTextureAvailable(st: SurfaceTexture, w: Int, h: Int) { Ps2Dvd.attach(st) }
                            override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, w: Int, h: Int) {}
                            override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean = Ps2Dvd.detach(st)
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
            if (Ps2Dvd.stageFailed()) Ps2Dvd.shaderBroke()
            Ps2Dvd.tick()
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
    Box(Modifier.fillMaxSize().pointerInput(unit) {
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
    Box(Modifier.fillMaxSize().pointerInput(page, unit) {
        detectTapGestures { p ->
            val fx = p.x / unit; val fy = p.y / unit
            if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
            if (fy in 86f..118f && fx in 32f..(MARK_X + Ps2DvdSettings.pages.size * MARK_PITCH)) {
                Ps2Dvd.setupPage(((fx - MARK_X + 2f) / MARK_PITCH).toInt().coerceIn(0, Ps2DvdSettings.pages.size - 1) - Ps2DvdSettings.page.intValue)
                return@detectTapGestures
            }
            val row = ((fy - ROW_Y + 8f) / ROW_PITCH).toInt()
            if (fy >= ROW_Y - 8f && row in items.indices) { if (row == c.levels.last().focus) c.confirm() else c.setFocus(row) }
        }
    }) {
        Canvas(Modifier.fillMaxSize()) {
            drawRect(Color.Black, Offset(-margin * unit, -200f * unit), Size((640f + 2f * margin) * unit, 900f * unit))
            // The pages' marks along the top, the open one blue, as the console's.
            for ((k, pg) in Ps2DvdSettings.pages.withIndex()) DvdSetupMark.draw(this, pg.mark, MARK_X + k * MARK_PITCH, MARK_Y, unit, k == page)
            ps2Text(font, "L1 / R1", MARK_X + Ps2DvdSettings.pages.size * MARK_PITCH + 10f, MARK_Y + 3f, unit, Color(0xFF505050), 0.45f)
            ps2Text(font, I18n.get(Ps2DvdSettings.pages[page].title), 40f, 122f, unit, Color(0xFFD8D8D8), 0.75f)
            for ((i, node) in items.withIndex()) {
                val s = node as? Ps2Node.Setting ?: continue
                val y = ROW_Y + i * ROW_PITCH
                val chosen = i == focus
                ps2Text(font, s.title, 40f, y, unit, if (chosen) Color(0xFF4898FF) else Color(0xFF8C8C8C), fitScale(font, s.title, 0.65f, 190f))
                if (!(chosen && editing != null)) ps2Text(font, s.value(), VALUE_X, y, unit, if (chosen) Color.White else Color(0xFFBDBDBD), fitScale(font, s.value(), 0.65f, 300f))
            }
            // A setting being changed: its choices in the blue box at its value, as the console's.
            val e = editing
            if (e != null) {
                val ed = e.node.editor as? Ps2Editor.Choice
                if (ed != null) {
                    val y0 = ROW_Y + focus * ROW_PITCH - 4f
                    val h = ed.labels.size * 30f + 10f
                    val w = (ed.labels.maxOf { font.width(it, 0.65f) } + 30f).coerceAtLeast(110f)
                    drawRect(Color(0xFF1C2478), Offset((VALUE_X - 10f) * unit, y0 * unit), Size(w * unit, h * unit))
                    for ((k, label) in ed.labels.withIndex()) {
                        val ly = y0 + 5f + k * 30f
                        if (k == e.choice) drawRect(Color(0xFF3448C0), Offset((VALUE_X - 6f) * unit, (ly - 1f) * unit), Size((w - 8f) * unit, 28f * unit))
                        ps2Text(font, label, VALUE_X, ly, unit, if (k == e.choice) Color.White else Color(0xFFAAAAAA), 0.65f)
                    }
                }
            }
            spans = ps2Hints(font, hints, unit)
        }
    }
}

/** Where Setup lays itself out on the frame, as the console's does: the marks, the rows and their values. */
private const val MARK_X = 36f
private const val MARK_Y = 92f
private const val MARK_PITCH = 26f
private const val ROW_Y = 196f
private const val ROW_PITCH = 36f
private const val VALUE_X = 245f

/**
 * Setup's page marks, drawn as the console's are: small pixel pictures (a page with an "A" for
 * Language, a television for Screen, a speaker for Audio), grey, the open page's filled in blue
 * with its detail dark. Each is 15 cells square, 1.3 frame pixels a cell.
 */
internal object DvdSetupMark {
    const val LANGUAGE = 0
    const val SCREEN = 1
    const val AUDIO = 2

    private const val CELL = 1.3f
    private val GREY = Color(0xFF9C9C9C)
    private val BLUE = Color(0xFF3550C8)
    private val DARK = Color(0xFF0C0C30)

    /** Grey, not chosen: '#' drawn. */
    private val OUTLINE = arrayOf(
        arrayOf(
            ".##########....",
            ".#........##...",
            ".#........#.#..",
            ".#........####.",
            ".#....##.....#.",
            ".#....##.....#.",
            ".#...#..#....#.",
            ".#...#..#....#.",
            ".#..######...#.",
            ".#..#....#...#.",
            ".#.#......#..#.",
            ".#.#......#..#.",
            ".#...........#.",
            ".#...........#.",
            ".#############.",
        ),
        arrayOf(
            "...............",
            "...............",
            ".#############.",
            "##...........##",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "##...........##",
            ".#############.",
            "....#######....",
            "...............",
            "...............",
        ),
        arrayOf(
            "...............",
            ".....#.......#.",
            "....##....#...#",
            "...#.#.....#..#",
            "####.#..#...#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "####.#..#...#.#",
            "...#.#.....#..#",
            "....##....#...#",
            ".....#.......#.",
            "...............",
            "...............",
        ),
    )

    /** Chosen: '#' blue, 'd' dark. */
    private val FILLED = arrayOf(
        arrayOf(
            ".##########....",
            ".###########...",
            ".############..",
            ".#############.",
            ".#####dd######.",
            ".#####dd######.",
            ".####d##d#####.",
            ".####d##d#####.",
            ".###dddddd####.",
            ".###d####d####.",
            ".##d######d###.",
            ".##d######d###.",
            ".#############.",
            ".#############.",
            ".#############.",
        ),
        arrayOf(
            "...............",
            "...............",
            ".#############.",
            "###############",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "###############",
            ".#############.",
            "....#######....",
            "...............",
            "...............",
        ),
        arrayOf(
            "...............",
            ".....#.......#.",
            "....##....#...#",
            "...###.....#..#",
            "######..#...#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######..#...#.#",
            "...###.....#..#",
            "....##....#...#",
            ".....#.......#.",
            "...............",
            "...............",
        ),
    )

    fun draw(scope: DrawScope, mark: Int, x: Float, y: Float, unit: Float, open: Boolean) {
        val rows = (if (open) FILLED else OUTLINE)[mark.coerceIn(0, 2)]
        val c = CELL * unit
        for ((r, line) in rows.withIndex()) for ((k, ch) in line.withIndex()) {
            val colour = when (ch) {
                '#' -> if (open) BLUE else GREY
                'd' -> DARK
                else -> continue
            }
            // A hair over a cell, so neighbours meet without seams.
            scope.drawRect(colour, Offset(x * unit + k * c, y * unit + r * c), Size(c + 0.6f, c + 0.6f))
        }
    }
}
