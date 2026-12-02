package com.armsx2.ui.ps2

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.memcard.MemcardCovers
import com.armsx2.ui.home.AnimatedPs2Icon
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * PS2 Mode's CD Player, as the BIOS's: the Audio CD stands beside the memory cards in the Browser,
 * and opens to the music as CDs (one for each folder of songs); a CD opens to its tracks as the BIOS
 * lists them (a cube for each, [Ps2CdStage]), and a track to the player, where the cube turns while
 * it plays. Cross on the player's buttons plays, pauses, stops and skips; Start plays or pauses, L1
 * and R1 step through the tracks; Triangle has the play options (Shuffle, Repeat, Repeat A-B).
 */

/** The BIOS's colours for the CD screens, off the GS's scale. */
private object CdColors {
    val Text = Color(0xFFBFBFBF)
    val Title = Color(0xFFDBDB00)
    val Button = Color(0xFF9F9F9F)
    val Cursor = Color(0xFF3CDCFF)
}

/** The Audio CD in the Browser: the music as CDs, one for each folder of songs. */
@Composable
internal fun ps2AudioCdNode(controller: Ps2Controller): Ps2Node.Folder {
    val context = LocalContext.current
    val picker = rememberPs2Picker()
    val scope = rememberCoroutineScope()
    val changes = Ps2Media.changes.intValue
    var albums by remember { mutableStateOf<List<Ps2Media.Album>?>(null) }
    LaunchedEffect(changes) {
        albums = withContext(Dispatchers.IO) { runCatching { Ps2Media.albums(context) }.getOrDefault(emptyList()) }
    }
    val title = str("ps2.cd.audioCd")
    val addFolder = str("setup.button.addFolder")
    val importSongs = str("ps2.media.importSongs")
    val removeFolder = str("ps2.media.removeFolder")
    val formats = I18n.get("ps2.media.plays").format(Ps2Media.formatList(Ps2Media.Kind.MUSIC))
    val none = str("ps2.cd.none")
    val tracksWord = str("ps2.cd.trackCount")
    val loading = str("ps2.cd.loading")
    val added = Ps2Media.folders(Ps2Media.Kind.MUSIC)
    val covers = Ps2Media.coversOn()
    val coversWord = str("ps2.cd.covers") + ": " + str(if (covers) "common.on" else "common.off")
    val changeCover = str("ps2.cd.changeCover")
    val originalCover = str("ps2.cd.originalCover")
    val cantCover = str("ps2.media.cantImport")
    val deleteWord = str("action.delete")
    val cantDelete = str("ps2.media.cantDelete")
    // Delete, asked as the console asks before it deletes a save: the CD's songs (Import's copies), and
    // the cover given to it once they are all gone.
    fun deleteAlbum(album: Ps2Media.Album) =
        controller.ask("$deleteWord\n${album.title}\n${tracksWord.format(album.tracks.size)}", yes = deleteWord) {
            scope.launch {
                val ok = withContext(Dispatchers.IO) {
                    Ps2Media.delete(context, Ps2Media.Kind.MUSIC, album.tracks).also { if (it) Ps2Media.clearCover(context, album.key) }
                }
                if (!ok) controller.tell(cantDelete)
            }
        }
    // Change Cover, as XMB Mode has it: a picture the album's cover (Album Covers comes on with it).
    fun chooseCover(album: Ps2Media.Album) = picker.file(changeCover, setOf("jpg", "jpeg", "png", "webp"), arrayOf("image/*")) { uri ->
        scope.launch {
            val ok = withContext(Dispatchers.IO) { Ps2Media.setCover(context, album.key) { context.contentResolver.openInputStream(uri)?.use { it.readBytes() } } }
            if (!ok) controller.tell(cantCover) else if (!Ps2Media.coversOn()) Ps2Media.setCoversOn(true)
        }
    }
    val tools = buildList {
        add(Ps2Option(coversWord) { Ps2Media.setCoversOn(!covers) })
        add(Ps2Option(addFolder) { picker.folder(addFolder) { doc -> Ps2Media.addFolder(Ps2Media.Kind.MUSIC, doc) } })
        add(Ps2Option(importSongs) {
            picker.file(importSongs, Ps2Media.AUDIO) { uri ->
                scope.launch {
                    val ok = withContext(Dispatchers.IO) { Ps2Media.import(context, Ps2Media.Kind.MUSIC, uri) }
                    if (!ok) controller.tell(I18n.get("ps2.media.cantImport"))
                }
            }
        })
        if (added.isNotEmpty()) add(Ps2Option(removeFolder) {
            controller.options = Ps2Controller.Options(removeFolder, added.map { id ->
                Ps2Option(Ps2Media.folderName(context, id)) { Ps2Media.removeFolder(Ps2Media.Kind.MUSIC, id) }
            })
        })
    }
    // Read again each time the disc is opened, so songs copied in meanwhile are there (live: the list
    // follows the reading as it lands). Not with a host: a list with one keeps the copy of the folder it
    // opened with, and its options and covers would not change with Album Covers.
    return Ps2Node.Folder(
        "disc.cd", title, art = Ps2Art.Disc("ICOBDISC"), layout = Ps2Layout.GRID, tools = tools, footnote = formats,
        live = true, onOpen = { Ps2Media.changes.intValue++ },
    ) {
        val list = albums ?: return@Folder listOf(Ps2Node.Line("cd.loading", loading))
        if (list.isEmpty()) listOf(Ps2Node.Line("cd.none", none))
        else list.map { album ->
            // Album Covers: the CD's own picture in the disc's place, where it has one.
            val cover = album.cover?.takeIf { covers }
            // Its own options: Change Cover, Original Cover once one was given, and Delete for Import's
            // copies (an added folder's songs are the user's own: Remove Folder takes the folder away).
            val chosen = album.cover?.contains("/ps2-cd-covers/") == true
            Ps2Node.Action(
                "album:${album.key}", album.title, sub = tracksWord.format(album.tracks.size),
                art = if (cover != null) Ps2Art.Image("acover:$cover") { withContext(Dispatchers.IO) { Ps2Media.coverBitmap(context, cover, 256) } }
                else Ps2Art.Disc("ICOBDISC"),
                options = listOfNotNull(
                    Ps2Option(changeCover) { chooseCover(album) },
                    if (chosen) Ps2Option(originalCover) { Ps2Media.clearCover(context, album.key) } else null,
                    if (album.owned) Ps2Option(deleteWord) { deleteAlbum(album) } else null,
                ),
            ) { Ps2Cd.openAlbum(context, controller, album) }
        }
    }
}

/** The CD Player's lists, opened from the albums: a CD's tracks, then the player. */
internal object Ps2Cd {
    /** The player's buttons, left to right, as the BIOS lays them out. */
    enum class Button { PREVIOUS, BACK, FORWARD, NEXT, PLAY, PAUSE, STOP }

    /** The CD whose tracks are open, so the player can show it; its tracks as the list shows them (a deleted one goes). */
    private var album: Ps2Media.Album? = null
    private var tracks by mutableStateOf<List<Ps2Media.Item>>(emptyList())

    /** Reads [album]'s tracks (their numbers' order) and opens them as the BIOS lists a CD's. */
    fun openAlbum(context: android.content.Context, controller: Ps2Controller, album: Ps2Media.Album) {
        val scope = kotlinx.coroutines.CoroutineScope(Dispatchers.Main)
        scope.launch {
            val list = withContext(Dispatchers.IO) { runCatching { Ps2Media.tracks(context, album) }.getOrDefault(album.tracks) }
            if (list.isEmpty()) { controller.tell(I18n.get("ps2.cd.none")); return@launch }
            // Album Covers: the player's cube wears the CD's picture, cut square.
            val art = album.cover?.takeIf { Ps2Media.coversOn() }?.let { c ->
                withContext(Dispatchers.IO) { Ps2Media.coverBitmap(context, c, 512)?.let(::squareOf) }
            }
            Ps2CdScene.setCover(art)
            this@Ps2Cd.album = album
            tracks = list
            Ps2CdScene.mode = Ps2CdScene.Mode.LIST
            Ps2CdScene.switchAt = 0L
            Ps2CdScene.count = list.size
            Ps2CdScene.topRow = 0
            // The menu's music gives way to the CD.
            Ps2Music.hold()
            controller.open(listFolder(context, controller, album), silent = true)
        }
    }

    private fun trackTitle(i: Int) = I18n.get("ps2.cd.track").format(i + 1)

    /** The track playing (or paused) on the open CD, -1 when none is: the list marks it and names it. */
    fun playingHere(): Int =
        if (Ps2CdAudio.state.value != Ps2CdAudio.State.STOPPED && album != null && Ps2CdAudio.album.value?.key == album?.key) Ps2CdAudio.track.intValue else -1

    /** Track [i]'s own name on the open CD, for the small line under "Track N". */
    fun songTitle(i: Int): String? = tracks.getOrNull(i)?.let { Ps2Media.songTitle(it) }

    /** The middle square of [b], for a cube's face. */
    private fun squareOf(b: android.graphics.Bitmap): android.graphics.Bitmap {
        val side = minOf(b.width, b.height)
        return if (b.width == b.height) b else android.graphics.Bitmap.createBitmap(b, (b.width - side) / 2, (b.height - side) / 2, side, side)
    }

    private fun listFolder(context: android.content.Context, controller: Ps2Controller, album: Ps2Media.Album): Ps2Node.Folder =
        Ps2Node.Folder(
            // Live: a track deleted leaves the list at once.
            "cd:${album.key}", album.title, layout = Ps2Layout.CD, live = true,
            onClose = {
                Ps2CdAudio.shutdown()
                Ps2CdScene.setCover(null)
                Ps2CdScene.resetTurn()
                Ps2CdScene.setTurning(false)
                Ps2Music.play(Ps2Music.Theme.MENU)
            },
        ) {
            tracks.indices.map { i -> Ps2Node.Action("track:$i", trackTitle(i)) { play(context, controller, album, tracks, i) } }
        }

    /** Cross on a track: the player comes in, and the track plays once the disc is up to speed, as the BIOS's does. */
    private fun play(context: android.content.Context, controller: Ps2Controller, album: Ps2Media.Album, list: List<Ps2Media.Item>, i: Int) {
        // The track already playing (or paused) on this CD: the player comes back in and the song goes on,
        // where pressing it again started it over.
        if (Ps2CdAudio.state.value != Ps2CdAudio.State.STOPPED && Ps2CdAudio.album.value?.key == album.key && Ps2CdAudio.track.intValue == i) {
            Ps2CdScene.playerTrack = i
            Ps2CdScene.mode = Ps2CdScene.Mode.PLAYER
            Ps2CdScene.switchAt = System.nanoTime()
            controller.open(playerFolder(controller), silent = true)
            controller.levels.lastOrNull()?.focus = Button.PLAY.ordinal
            return
        }
        Ps2CdAudio.stop()
        Ps2CdScene.resetTurn()
        Ps2CdScene.setTurning(false)
        Ps2CdScene.playerTrack = i
        Ps2CdAudio.track.intValue = i
        Ps2CdScene.mode = Ps2CdScene.Mode.PLAYER
        Ps2CdScene.switchAt = System.nanoTime()
        controller.open(playerFolder(controller), silent = true)
        controller.levels.lastOrNull()?.focus = Button.PLAY.ordinal
        val token = Ps2CdScene.switchAt
        spinning = token
        kotlinx.coroutines.CoroutineScope(Dispatchers.Main).launch {
            // The BIOS's player starts the track 70 frames after the press, unless a button (Play,
            // Pause, Stop, Start) took over meanwhile; Previous and Next pick the track it starts.
            delay((SPIN_UP / Ps2CdScene.FPS * 1000f).toLong())
            if (spinning == token && Ps2CdScene.switchAt == token && Ps2CdScene.mode == Ps2CdScene.Mode.PLAYER &&
                Ps2CdAudio.state.value == Ps2CdAudio.State.STOPPED) {
                spinning = 0L
                Ps2CdAudio.play(context, album, list, Ps2CdAudio.track.intValue.coerceIn(0, list.size - 1))
            }
        }
    }

    /** The press that is bringing the disc up to speed (its switch time), or 0: its track has not started yet. */
    @Volatile private var spinning = 0L

    /** Frames from the press to the track playing: the BIOS's disc coming up to speed. */
    private const val SPIN_UP = 70f

    private fun playerFolder(controller: Ps2Controller): Ps2Node.Folder =
        Ps2Node.Folder(
            "cdplay", album?.title.orEmpty(), layout = Ps2Layout.CD_PLAY,
            onClose = {
                Ps2CdScene.mode = Ps2CdScene.Mode.LIST
                Ps2CdScene.switchAt = System.nanoTime()
                // Back on the list, the chosen track is the one playing.
                controller.levels.lastOrNull()?.let { it.focus = Ps2CdAudio.track.intValue.coerceIn(0, (it.children.size - 1).coerceAtLeast(0)) }
            },
        ) {
            Button.entries.map { b -> Ps2Node.Action("cdbutton:${b.name}", "") { press(b) } }
        }


    /** What a player button does. */
    fun press(b: Button) {
        val ctx = MainActivityRuntimeContext.get() ?: return
        // Play, Pause or Stop while the disc comes up to speed: the button decides, not the wait.
        if (b == Button.PLAY || b == Button.PAUSE || b == Button.STOP) spinning = 0L
        when (b) {
            Button.PREVIOUS -> { Ps2CdAudio.previous(); Ps2CdScene.playerTrack = Ps2CdAudio.track.intValue }
            Button.NEXT -> { Ps2CdAudio.next(); Ps2CdScene.playerTrack = Ps2CdAudio.track.intValue }
            Button.BACK -> Ps2CdAudio.seekBy(-10_000)
            Button.FORWARD -> Ps2CdAudio.seekBy(10_000)
            Button.PLAY -> playOrResume(ctx)
            Button.PAUSE -> if (Ps2CdAudio.state.value == Ps2CdAudio.State.PLAYING) Ps2CdAudio.pause() else if (Ps2CdAudio.state.value == Ps2CdAudio.State.PAUSED) Ps2CdAudio.resume()
            Button.STOP -> Ps2CdAudio.stop()
        }
    }

    private fun playOrResume(ctx: android.content.Context) {
        when (Ps2CdAudio.state.value) {
            Ps2CdAudio.State.PAUSED -> Ps2CdAudio.resume()
            Ps2CdAudio.State.STOPPED -> {
                val a = album ?: return
                if (tracks.isNotEmpty()) Ps2CdAudio.play(ctx, a, tracks, Ps2CdAudio.track.intValue.coerceIn(0, tracks.size - 1))
            }
            Ps2CdAudio.State.PLAYING -> {}
        }
    }

    /** Start in the CD screens: play, or pause what plays. */
    fun startButton() {
        val ctx = MainActivityRuntimeContext.get() ?: return
        spinning = 0L
        if (Ps2CdAudio.state.value == Ps2CdAudio.State.PLAYING) Ps2CdAudio.pause() else playOrResume(ctx)
    }

    /** L1 and R1: the track before or after. */
    fun step(d: Int) {
        if (Ps2CdAudio.tracks.value.isEmpty()) return
        if (d < 0) Ps2CdAudio.previous() else Ps2CdAudio.next()
        Ps2CdScene.playerTrack = Ps2CdAudio.track.intValue
    }

    /**
     * Triangle in the CD screens: the play options, worded with how each is set now; on the list, Delete
     * too for a track Import copied in.
     */
    fun showOptions(controller: Ps2Controller) {
        val level = controller.levels.lastOrNull() ?: return
        val inPlayer = (level.node as? Ps2Node.Folder)?.layout == Ps2Layout.CD_PLAY
        val item = if (inPlayer) null else tracks.getOrNull(level.focus)
        val delete = item?.takeIf { it.owned }?.let { listOf(Ps2Option(I18n.get("action.delete")) { deleteTrack(controller, it) }) }.orEmpty()
        Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
        controller.options = Ps2Controller.Options(I18n.get("ps2.cd.playOptions"), playOptions(inPlayer) + delete)
    }

    /**
     * Delete on a track, asked as the console asks before it deletes a save: the song (Import's copy)
     * leaves the CD, which closes once it has none. If it was playing, the player stops.
     */
    private fun deleteTrack(controller: Ps2Controller, item: Ps2Media.Item) {
        val word = I18n.get("action.delete")
        controller.ask("$word\n${Ps2Media.songTitle(item)}", yes = word) {
            val ctx = MainActivityRuntimeContext.get() ?: return@ask
            val key = album?.key
            if (Ps2CdAudio.album.value?.key == key && Ps2CdAudio.track.intValue == tracks.indexOf(item)) Ps2CdAudio.stop()
            kotlinx.coroutines.CoroutineScope(Dispatchers.Main).launch {
                val ok = withContext(Dispatchers.IO) { Ps2Media.delete(ctx, Ps2Media.Kind.MUSIC, listOf(item)) }
                if (!ok) { controller.tell(I18n.get("ps2.media.cantDelete")); return@launch }
                val i = tracks.indexOf(item)
                if (i < 0) return@launch
                if (Ps2CdAudio.album.value?.key == key) Ps2CdAudio.drop(i)
                tracks = tracks.filterIndexed { j, _ -> j != i }
                val list = controller.levels.lastOrNull()?.takeIf { it.node.key == "cd:$key" } ?: return@launch
                if (tracks.isEmpty()) {
                    if (key != null) withContext(Dispatchers.IO) { Ps2Media.clearCover(ctx, key) }
                    controller.back()
                } else list.focus = list.focus.coerceAtMost(tracks.size - 1)
            }
        }
    }

    private fun playOptions(inPlayer: Boolean): List<Ps2Option> {
        fun onOff(on: Boolean) = I18n.get(if (on) "common.on" else "common.off")
        return listOf(
            Ps2Option(I18n.get("memcard.viewer.shuffle") + ": " + onOff(Ps2CdAudio.shuffle.value)) {
                Ps2CdAudio.shuffle.value = !Ps2CdAudio.shuffle.value
                Ps2CdAudio.reorder()
            },
            Ps2Option(I18n.get("ps2.cd.repeat") + ": " + I18n.get(REPEAT_WORDS[Ps2CdAudio.repeat.value.ordinal])) {
                Ps2CdAudio.repeat.value = Ps2CdAudio.Repeat.entries[(Ps2CdAudio.repeat.value.ordinal + 1) % 3]
            },
        ) + (if (inPlayer) listOf(Ps2Option(I18n.get(abWord())) { Ps2CdAudio.markAb() }) else emptyList())
    }

    private fun abWord(): String = when {
        Ps2CdAudio.abStart.longValue < 0L -> "ps2.cd.abSetA"
        Ps2CdAudio.abEnd.longValue < 0L -> "ps2.cd.abSetB"
        else -> "ps2.cd.abClear"
    }

    private val REPEAT_WORDS = arrayOf("common.off", "ps2.cd.oneTrack", "ps2.cd.allTracks")

    /** The modes on, as the player's top bar lists them. */
    fun modes(): String = buildList {
        if (Ps2CdAudio.shuffle.value) add(I18n.get("memcard.viewer.shuffle"))
        if (Ps2CdAudio.repeat.value != Ps2CdAudio.Repeat.OFF) add(I18n.get("ps2.cd.repeat") + " " + I18n.get(REPEAT_WORDS[Ps2CdAudio.repeat.value.ordinal]))
        if (Ps2CdAudio.abStart.longValue >= 0L) add(if (Ps2CdAudio.abEnd.longValue >= 0L) "A-B" else "A-")
    }.joinToString("   ")
}

/** The app's context for the player's buttons, which run outside any composition. */
internal object MainActivityRuntimeContext {
    @Volatile private var ref: java.lang.ref.WeakReference<android.content.Context>? = null
    fun set(context: android.content.Context) { ref = java.lang.ref.WeakReference(context.applicationContext) }
    fun get(): android.content.Context? = ref?.get()
}

/** The player's buttons on TEXBCDPB, as the BIOS draws them: each one's cell on the sheet and its place on the frame. */
private class CdButtonArt(val u0: Float, val v0: Float, val u1: Float, val v1: Float, val x0: Float, val y0: Float)

private val CD_BUTTONS = arrayOf(
    CdButtonArt(0.5f, 27.5f, 41.5f, 54.5f, 290f, 272f),      // previous
    CdButtonArt(0.5f, 81.5f, 37.5f, 101f, 336f, 275.25f),    // back
    CdButtonArt(0.5f, 101.5f, 37.5f, 121f, 385f, 275.25f),   // forward
    CdButtonArt(0.5f, 54.5f, 41.5f, 81.5f, 425f, 272f),      // next
    CdButtonArt(0.5f, 0.5f, 38.5f, 27.5f, 480f, 272f),       // play
    CdButtonArt(41.5f, 27.5f, 64.5f, 54.5f, 528f, 272f),     // pause
    CdButtonArt(38.5f, 0.5f, 62.5f, 26.5f, 565f, 272f),      // stop
)

/**
 * The CD Player's screens over the scene: the track list (the CD's name and the track chosen along
 * the top, each cube's number, the orb on the chosen one) and the player (the track, its time and
 * the buttons), crossing over as the BIOS's do in 30 frames.
 */
@Composable
internal fun Ps2CdView(font: Ps2ComposeFont, unit: Float) {
    val c = Ps2Ui.controller
    val context = LocalContext.current
    remember { MainActivityRuntimeContext.set(context); 0 }
    val levels = c.levels
    val top = levels.lastOrNull() ?: return
    val inPlayer = (top.node as? Ps2Node.Folder)?.layout == Ps2Layout.CD_PLAY
    val listLevel = if (inPlayer) levels.getOrNull(levels.size - 2) else top
    val listFolder = listLevel?.node as? Ps2Node.Folder ?: return
    val tracks = listLevel.children
    val n = tracks.size
    val focus = listLevel.focus.coerceIn(0, (n - 1).coerceAtLeast(0))
    val cols = Ps2CdScene.columns(n)
    val topRow = remember(listFolder.key) { intArrayOf(0) }
    val row = focus / cols
    if (row < topRow[0]) topRow[0] = row
    if (row >= topRow[0] + Ps2CdScene.MAX_ROWS) topRow[0] = row - Ps2CdScene.MAX_ROWS + 1
    val roomColour by rememberPs2RoomColor(null)
    androidx.compose.runtime.SideEffect {
        Ps2CdScene.count = n
        Ps2CdScene.chosen = focus
        Ps2CdScene.topRow = topRow[0]
        Ps2CdScene.roomColour = roomColour?.let { (it.toArgb() and 0xFFFFFF) or 0x01000000 } ?: 0
        if (Ps2CdAudio.tracks.value.isNotEmpty()) Ps2CdScene.playerTrack = Ps2CdAudio.track.intValue
    }
    // The cube turns while a track plays (from when the player is in), holds while paused and stands
    // square again when stopped, as the BIOS's does.
    val state = Ps2CdAudio.state.value
    LaunchedEffect(state, inPlayer) {
        when (state) {
            Ps2CdAudio.State.PLAYING -> {
                val left = Ps2CdScene.SWITCH - Ps2CdScene.switchFrames(System.nanoTime())
                if (left > 0f) delay((left / Ps2CdScene.FPS * 1000f).toLong())
                Ps2CdScene.setTurning(true)
            }
            Ps2CdAudio.State.PAUSED -> Ps2CdScene.setTurning(false)
            Ps2CdAudio.State.STOPPED -> { Ps2CdScene.setTurning(false); Ps2CdScene.resetTurn() }
        }
    }
    var now by remember { mutableLongStateOf(System.nanoTime()) }
    LaunchedEffect(Unit) { while (true) withFrameMillis { now = System.nanoTime() } }
    // The orb glides between the cubes as the BIOS's does.
    val orbAt = FloatArray(3)
    Ps2CdScene.facePoint(focus, topRow[0], n, upper = false, out = orbAt)
    orbAt[1] += 0.6f
    val orbP = FloatArray(2)
    Ps2CdScene.project(orbAt[0], orbAt[1], orbAt[2], orbP)
    val ox by animateFloatAsState(orbP[0], tween(200), label = "cdOrbX")
    val oy by animateFloatAsState(orbP[1], tween(200), label = "cdOrbY")
    val margin = LocalPs2Margin.current
    val vmargin = LocalPs2VMargin.current
    var spans by remember { mutableStateOf<List<Triple<Ps2Button, Float, Float>>>(emptyList()) }
    val hints = buildList {
        add(Ps2Hint(Ps2Button.CROSS, str("ps2.enter")))
        add(Ps2Hint(Ps2Button.CIRCLE, str("action.back")))
        add(Ps2Hint(Ps2Button.TRIANGLE, str("ps2.cd.playOptions")))
    }
    val albumTitle = listFolder.title.ifBlank { str("ps2.cd.audioCd") }
    val nowPlayingWord = str("ps2.cd.nowPlaying")
    val glow = Ps2Assets.orbGlow.value
    val buttons = Ps2Assets.cdButtons.value
    Box(
        Modifier.fillMaxSize().pointerInput(listFolder.key, unit) {
            detectTapGestures { p ->
                val fx = p.x / unit; val fy = p.y / unit
                if (fy > 392f) { ps2HintAt(spans, fx)?.let { Ps2Ui.handle(it) }; return@detectTapGestures }
                val player = (c.levels.lastOrNull()?.node as? Ps2Node.Folder)?.layout == Ps2Layout.CD_PLAY
                if (player) {
                    val hit = CD_BUTTONS.indexOfFirst { b -> fx in (b.x0 - 4f)..(b.x0 + (b.u1 - b.u0) + 4f) && fy in (b.y0 - 10f)..(b.y0 + 40f) }
                    if (hit >= 0) { if (hit == c.levels.last().focus) c.confirm() else c.setFocus(hit) }
                    return@detectTapGestures
                }
                val count = Ps2CdScene.count
                val first = Ps2CdScene.topRow * Ps2CdScene.columns(count)
                val last = minOf(count, first + Ps2CdScene.columns(count) * Ps2CdScene.MAX_ROWS)
                val q = FloatArray(3); val s = FloatArray(2)
                var best = -1; var bestD = Float.MAX_VALUE
                for (i in first until last) {
                    Ps2CdScene.centre(i, Ps2CdScene.topRow, count, q)
                    Ps2CdScene.project(q[0], q[1], q[2], s)
                    val d = abs(s[0] - fx) + abs(s[1] - fy)
                    if (d < bestD) { bestD = d; best = i }
                }
                if (best >= 0 && bestD < 70f) { if (best == c.levels.last().focus) c.confirm() else c.setFocus(best) }
            }
        },
    ) {
        // Until the scene has its own CD room on the screen ([Ps2Room.cdDrawn]), the Browser's room,
        // which is the track list's, stands in for it: the switch left a frame or two of black.
        Canvas(Modifier.fillMaxSize()) {
            if (!Ps2Room.cdDrawn.value) browserRoom(unit, margin = margin, colour = roomColour, vmargin = vmargin)
        }
        // The disc at the top left, as the BIOS lays its disc (ICOBDISC) by the CD's name.
        Box(Modifier.fillMaxSize().graphicsLayer { alpha = 1f - Ps2CdScene.playerWeight(now) }) {
            AnimatedPs2Icon(
                key = "bios:ICOBDISC:bar",
                load = { Ps2BiosIcons.load(context, "ICOBDISC", yaw = 0f) },
                options = CD_BAR_ICON,
                aspect = MemcardCovers.COVER_H.toFloat() / MemcardCovers.COVER_W,
                maxWidth = 120,
                modifier = Modifier.offset((49f - 29f).framePx(unit), (72f - 29f).framePx(unit)).size(58f.framePx(unit), 58f.framePx(unit)),
                animate = false,
            )
        }
        Canvas(Modifier.fillMaxSize()) {
            val t = now
            val w = Ps2CdScene.playerWeight(t)
            val f = Ps2CdScene.switchFrames(t)
            if (!Ps2Aspect.full) {
                drawRect(Color.Black, Offset(-margin * unit, 0f), Size((640f + 2f * margin) * unit, 56f * unit))
                drawRect(Color.Black, Offset(-margin * unit, 392f * unit), Size((640f + 2f * margin) * unit, size.height - 392f * unit))
            }
            // The list: its CD's name and the chosen track along the top, the numbers, the orb.
            val la = 1f - w
            if (la > 0f) {
                ps2Text(font, albumTitle, 76f, 54.6f, unit, CdColors.Text, fitScale(font, albumTitle, 0.75f, 360f), la * 127f / 128f)
                ps2TextRight(font, I18n.get("ps2.cd.track").format(focus + 1), 618f, 54.6f, unit, CdColors.Title, 0.75f, la * 127f / 128f)
                // The chosen track's own name, small, under it (the BIOS gives only the number).
                Ps2Cd.songTitle(focus)?.let { name -> ps2TextRight(font, name, 618f, 76f, unit, CdColors.Text, fitScale(font, name, 0.45f, 260f), la * 127f / 128f) }
                // Now Playing, on its own line in the band over the CD's name (the BIOS leaves it empty; black
                // in 4:3), so it never meets the chosen track's name: the play (or pause) mark, the track,
                // its name and how far in.
                val playingNow = Ps2Cd.playingHere()
                if (playingNow >= 0) {
                    val secs = (Ps2CdAudio.poll() / 1000L).toInt()
                    val line = listOfNotNull(
                        nowPlayingWord, I18n.get("ps2.cd.track").format(playingNow + 1), Ps2Cd.songTitle(playingNow), "%02d:%02d".format(secs / 60, secs % 60),
                    ).joinToString("  ")
                    if (buttons != null) {
                        val art = CD_BUTTONS[if (Ps2CdAudio.state.value == Ps2CdAudio.State.PAUSED) Ps2Cd.Button.PAUSE.ordinal else Ps2Cd.Button.PLAY.ordinal]
                        val bw = art.u1 - art.u0; val bh = art.v1 - art.v0
                        val sc = fitScale(font, line, 0.45f, NOW_PLAYING_WIDTH - bw * 10f / bh - 5f)
                        // The mark grows and shrinks with the line and sits on its letters, which fill the
                        // glyph cell (40 * sc tall) around 21 * sc down.
                        val h = 22f * sc; val wd = bw * h / bh
                        drawImage(buttons, IntOffset(art.u0.toInt(), art.v0.toInt()), IntSize(bw.roundToInt(), bh.roundToInt()),
                            IntOffset((84f * unit).roundToInt(), ((NOW_PLAYING_Y + 21f * sc - h / 2f) * unit).roundToInt()), IntSize((wd * unit).roundToInt(), (h * unit).roundToInt()),
                            alpha = la, colorFilter = ColorFilter.tint(CdColors.Cursor, BlendMode.Modulate))
                        ps2Text(font, line, 84f + wd + 11f * sc, NOW_PLAYING_Y, unit, CdColors.Text, sc, la * 127f / 128f)
                    } else ps2Text(font, line, 84f, NOW_PLAYING_Y, unit, CdColors.Text, fitScale(font, line, 0.45f, NOW_PLAYING_WIDTH), la * 127f / 128f)
                }
                val first = topRow[0] * cols
                val last = minOf(n, first + cols * Ps2CdScene.MAX_ROWS)
                val q = FloatArray(3); val s = FloatArray(2)
                if (glow != null && n > 0) {
                    val size = 122.9f
                    drawImage(glow, dstOffset = IntOffset(((ox - size / 2f) * unit).roundToInt(), ((oy - size / 2f) * unit).roundToInt()),
                        dstSize = IntSize((size * unit).roundToInt(), (size * unit).roundToInt()), alpha = la,
                        colorFilter = ColorFilter.tint(Color(118f / 128f, 118f / 128f, 118f / 128f), BlendMode.Modulate), blendMode = BlendMode.Plus)
                }
                for (i in first until last) {
                    Ps2CdScene.facePoint(i, topRow[0], n, upper = true, out = q)
                    Ps2CdScene.project(q[0], q[1], q[2], s)
                    val sc = Ps2CdScene.numberScale(q[2])
                    if (i == playingNow) {
                        // The playing track's number in the cursor's cyan, coming and going as the BIOS's cursor does.
                        val beat = sin(t / 1e9f * 59.94f / 69f * 2f * PI.toFloat())
                        ps2TextCentred(font, "${i + 1}", s[0], s[1] - 20f * sc, unit, CdColors.Cursor, sc, la * ((107f + 96f * beat) / 128f).coerceIn(0.35f, 1f))
                    } else ps2TextCentred(font, "${i + 1}", s[0], s[1] - 20f * sc, unit, CdColors.Text, sc, la * 100f / 128f)
                }
                // More rows below or above: the BIOS's blue marker.
                if (last < n) cdArrow(320f, 355.25f, down = true, unit = unit, alpha = la)
                if (first > 0) cdArrow(320f, 104f, down = false, unit = unit, alpha = la)
            }
            // The player: the track and its time, the buttons.
            if (w > 0f) {
                val pos = Ps2CdAudio.poll()
                val track = Ps2CdAudio.track.intValue
                ps2TextCentred(font, I18n.get("ps2.cd.track").format(track + 1), 433.5f, 145f, unit, CdColors.Title, 1f, w * 127f / 128f)
                // The song's own name, small, under the number.
                // The playing CD's, else the open one's (the disc still spinning up has not started it).
                (Ps2CdAudio.tracks.value.getOrNull(track)?.let { Ps2Media.songTitle(it) } ?: Ps2Cd.songTitle(track))?.let { name ->
                    ps2TextCentred(font, name, 433.5f, 180f, unit, CdColors.Text, fitScale(font, name, 0.5f, 330f), w * 127f / 128f)
                }
                val secs = (pos / 1000L).toInt()
                ps2TextCentred(font, I18n.get("ps2.cd.time").format(secs / 60, secs % 60), 439f, 217f, unit, CdColors.Text, 1f, w * 127f / 128f)
                val modes = Ps2Cd.modes()
                if (modes.isNotEmpty()) ps2TextRight(font, modes, 618f, 54.6f, unit, CdColors.Text, 0.75f, w * 127f / 128f)
                if (buttons != null) {
                    val cursor = c.levels.lastOrNull()?.takeIf { inPlayer }?.focus ?: -1
                    val playing = when (Ps2CdAudio.state.value) {
                        Ps2CdAudio.State.PLAYING -> Ps2Cd.Button.PLAY.ordinal
                        Ps2CdAudio.State.PAUSED -> Ps2Cd.Button.PAUSE.ordinal
                        Ps2CdAudio.State.STOPPED -> Ps2Cd.Button.STOP.ordinal
                    }
                    // The cursor's glow comes and goes, a beat every 69 frames, as the BIOS's does.
                    val beat = sin((f / 69f) * 2f * PI.toFloat() - PI.toFloat() / 2f)
                    for ((k, b) in CD_BUTTONS.withIndex()) {
                        val bw = b.u1 - b.u0; val bh = b.v1 - b.v0
                        // A sheet smaller than the BIOS's own (another BIOS's) has no such button.
                        if (b.u0.toInt() + bw.roundToInt() > buttons.width || b.v0.toInt() + bh.roundToInt() > buttons.height) continue
                        val dst = IntOffset((b.x0 * unit).roundToInt(), (b.y0 * unit).roundToInt())
                        val dsz = IntSize((bw * unit).roundToInt(), (bh * unit).roundToInt())
                        val src = IntOffset(b.u0.toInt(), b.v0.toInt())
                        val ssz = IntSize(bw.roundToInt(), bh.roundToInt())
                        when (k) {
                            cursor -> {
                                // Its alpha swings from 11 to 203 (of 128): past 128 the GS lays it on brighter.
                                val a = (107f + 96f * beat) / 128f
                                drawImage(buttons, src, ssz, dst, dsz, alpha = w * a.coerceIn(0f, 1f), colorFilter = ColorFilter.tint(CdColors.Cursor, BlendMode.Modulate))
                                if (a > 1f) drawImage(buttons, src, ssz, dst, dsz, alpha = w * (a - 1f).coerceIn(0f, 1f), colorFilter = ColorFilter.tint(CdColors.Cursor, BlendMode.Modulate), blendMode = BlendMode.Plus)
                            }
                            playing -> {
                                val white = (beat + 1f) / 2f
                                val tint = lerpColour(CdColors.Button, Color.White, white)
                                drawImage(buttons, src, ssz, dst, dsz, alpha = w * 127f / 128f, colorFilter = ColorFilter.tint(tint, BlendMode.Modulate))
                            }
                            else -> drawImage(buttons, src, ssz, dst, dsz, alpha = w * 127f / 128f, colorFilter = ColorFilter.tint(CdColors.Button, BlendMode.Modulate))
                        }
                    }
                }
            }
            // The hints go as the screens change and come back after, as the BIOS's do.
            val ha = if (f >= 1e5f) 1f else when {
                f < 9f -> 1f - f / 9f
                f < 27f -> 0f
                else -> ((f - 27f) / 9f).coerceIn(0f, 1f)
            }
            spans = ps2Hints(font, hints, unit, alpha = ha)
        }
    }
}

/** The disc by the CD's name, seen as the Browser sees its discs (about 43 degrees down). */
private val CD_BAR_ICON = com.armsx2.memcard.Ps2IconRenderer.Options(
    yaw = 0f, time = 0f, background = false, anchorBottom = false, pitch = 0.8004f, fill = 0.9f, perspective = 20.4f,
)

/**
 * The Now Playing line's glyph cell top: its letters (about 43 to 52 at full size) end inside the
 * 56-pixel band over the CD's name, short of the name's own letters (from about 63).
 */
private const val NOW_PLAYING_Y = 38f

/** The Now Playing line's room, from the CD's name to the right edge of "Track N" (84 to 618). */
private const val NOW_PLAYING_WIDTH = 534f

private fun lerpColour(a: Color, b: Color, t: Float) = Color(a.red + (b.red - a.red) * t, a.green + (b.green - a.green) * t, a.blue + (b.blue - a.blue) * t, 1f)

/** The BIOS's marker for more rows: a blue triangle, lighter across its base, [down] or up, its base's middle at ([x], [y]). */
private fun DrawScope.cdArrow(x: Float, y: Float, down: Boolean, unit: Float, alpha: Float) {
    val tipY = if (down) y + 15.5f else y - 15.5f
    val path = Path().apply {
        moveTo((x - 11.6f) * unit, y * unit); lineTo((x + 11.6f) * unit, y * unit); lineTo(x * unit, tipY * unit); close()
    }
    drawPath(path, androidx.compose.ui.graphics.Brush.verticalGradient(
        listOf(Color(40, 80, 180), Color(0, 0, 160)), startY = y * unit, endY = tipY * unit,
    ), alpha = alpha)
}

