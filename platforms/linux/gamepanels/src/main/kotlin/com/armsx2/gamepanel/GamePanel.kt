// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas

/**
 * Desktop/Linux counterpart to Android's GamePanel object. Exposes [miles] and [toggleMiles]
 * expected by gauge classes (Burnout, GTA, Scarface) and owns the game-panel state machine
 * driven by pcsx2-qt.
 */
internal object GamePanel {
    @Volatile
    var miles: Boolean = false

    @Volatile
    private var activeSession: DesktopSession? = null

    fun bind(session: DesktopSession) {
        activeSession = session
        miles = session.miles
    }

    fun toggleMiles() {
        val next = !miles
        miles = next
        activeSession?.applyMiles(next)
    }
}

class PendingLoad internal constructor(
    val ticket: Any,
    val gameId: Int,
    val generation: Int,
    val scene: Int,
    internal val gauges: GameGauges,
    internal val receiver: PictureReceiver,
    val beforeTextures: Map<String, Bitmap>,
    val besideOld: Boolean,
)

class DesktopSession {
    var miles: Boolean = false
        private set
    var paused: Boolean = false
        private set
    var onScreen: Boolean = false
        private set

    internal var gauges: GameGauges? = null
        private set
    internal var frame: GamePanelFrame = GamePanelFrame()
        private set
    internal var pictures: Pictures = Pictures(emptyMap())
        private set
    var discToCome: Boolean = false
        private set

    private var next = GamePanelFrame()
    private var game = 0
    private var generation = 0
    private var scene = 0
    private var lastReading = GamePanelRules.NEVER
    private var lastSeen = GamePanelRules.NEVER

    var revision: Int = 0
        private set

    private var textures: Map<String, Bitmap> = emptyMap()
    private val search = PictureSearch()
    private val repainting = Repainting()
    private val mapChange = MapChange<Pictures>()
    private var loadingTicket: Any? = null

    private val stream = DrawStream()
    private val pen = Pen()
    private var lastFit = GamePanelFit(0, 0)
    private var lastBarHeight = 0

    fun bumpRevision() {
        revision++
    }

    fun applyMiles(value: Boolean) {
        if (miles == value) return
        miles = value
        GamePanel.miles = value
        revision++
    }

    fun forget() {
        start(0, 0, 0)
        gauges = null
        pen.pictures = Pictures(emptyMap())
        pen.gameFont = null
        pen.places.clear()
        lastReading = GamePanelRules.NEVER
        lastSeen = GamePanelRules.NEVER
        paused = false
    }

    private fun start(id: Int, newGeneration: Int, newScene: Int) {
        if (id != game) {
            gauges = PanelGame.entries.getOrNull(id)?.gauges?.invoke()
            stream.clearBitmapCache()
        } else {
            gauges?.reset()
        }
        if (id != game || newScene != scene) {
            val same = gauges.takeIf { id == game }
            textures = same?.let { textures.filterKeys(it::stays) }.orEmpty()
            mapChange.begin(same != null && newGeneration == generation && same.beside(frame[Field.Scene], newScene))
            if (!mapChange.oldStays) {
                pictures = Pictures(textures)
                stream.clearBitmapCache()
            }
            search.startOver(same?.ofScene ?: -1)
        } else {
            search.again()
        }
        game = id
        generation = newGeneration
        scene = newScene
        loadingTicket = null
        repainting.again()
        revision++
    }

    data class UpdateResult(
        val flags: Int,
        val revision: Int,
        val drawnItems: Int,
        val barGround: Int,
        val barText: Int,
        val barAccent: Int,
        val loadGame: Int,
        val loadGeneration: Int,
        val loadScene: Int,
        val loadMissing: Int,
        val loadChanged: Int,
    )

    companion object {
        const val FLAG_HAS_GAUGES = 1 shl 0
        const val FLAG_SHOW_GAUGES = 1 shl 1
        const val FLAG_REVISION_CHANGED = 1 shl 2
        const val FLAG_WANTS_LOAD = 1 shl 3

        @JvmStatic
        fun schemaCounts(): IntArray = intArrayOf(
            PanelGame.entries.size,
            Field.entries.size,
            Item.entries.size,
            GamePanelFrame().values.size,
        )

        @JvmStatic
        fun defaultUsesMiles(country: String): Boolean = GamePanelRules.usesMiles(country)
    }

    @Synchronized
    fun update(
        values: IntArray,
        nowMs: Long,
        vmActive: Boolean,
        isPaused: Boolean,
        isOnScreen: Boolean,
    ): UpdateResult {
        GamePanel.bind(this)
        val revBefore = revision
        onScreen = isOnScreen

        if (!vmActive) {
            if (gauges != null || lastSeen != GamePanelRules.NEVER) forget()
        } else {
            paused = isPaused
            val copyLen = minOf(values.size, next.values.size)
            System.arraycopy(values, 0, next.values, 0, copyLen)
            if (copyLen < next.values.size) next.values.fill(0, copyLen, next.values.size)

            if (next[Field.Id] != 0) lastSeen = nowMs
            if (next[Field.Valid] == 0) {
                if (!GamePanelRules.recent(lastReading, nowMs)) gauges?.reset()
            } else {
                if (!GamePanelRules.recent(lastReading, nowMs)) search.again()
                lastReading = nowMs
                if (next[Field.Id] != game || next[Field.Generation] != generation || next[Field.Scene] != scene) {
                    start(next[Field.Id], next[Field.Generation], next[Field.Scene])
                }
                mapChange.next(frame, next, gauges?.ofMap.orEmpty())?.let {
                    pictures = it
                    revision++
                }
                if (!next.values.contentEquals(frame.values)) revision++
                val prev = frame
                frame = next
                next = prev
                if (!paused && gauges?.sample(frame, nowMs) == true) revision++
                if (discToCome != search.discToCome) {
                    discToCome = !discToCome
                    revision++
                }
            }
        }

        val showGauges = gauges != null && GamePanelRules.recent(lastReading, nowMs)
        val drawnMask = gauges?.takeIf { onScreen && showGauges }?.draws(pictures)?.sumOf { 1 shl it.ordinal } ?: 0
        val bar = gauges?.bar

        var loadMissing = 0
        var loadChanged = 0
        val currentGauges = gauges
        if (vmActive && showGauges && currentGauges != null && loadingTicket == null) {
            loadMissing = search.due(nowMs, needed = !search.complete && currentGauges.needed(frame).any { it !in pictures })
            loadChanged = if (repainting.due(currentGauges.painted(frame), nowMs)) currentGauges.changing else 0
        }

        var flags = 0
        if (gauges != null) flags = flags or FLAG_HAS_GAUGES
        if (showGauges) flags = flags or FLAG_SHOW_GAUGES
        if (revision != revBefore) flags = flags or FLAG_REVISION_CHANGED
        if ((loadMissing or loadChanged) != 0) flags = flags or FLAG_WANTS_LOAD

        return UpdateResult(
            flags = flags,
            revision = revision,
            drawnItems = drawnMask,
            barGround = bar?.ground ?: 0xff11151c.toInt(),
            barText = bar?.text ?: 0xffe6eaf0.toInt(),
            barAccent = bar?.accent ?: 0xff7fb2ff.toInt(),
            loadGame = game,
            loadGeneration = generation,
            loadScene = scene,
            loadMissing = loadMissing,
            loadChanged = loadChanged,
        )
    }

    @Synchronized
    fun beginLoad(gameId: Int, gen: Int, sc: Int, missingParts: Int): PendingLoad? {
        val drawing = gauges ?: return null
        if (gameId != game || gen != generation || sc != scene) return null
        val ticket = Any()
        loadingTicket = ticket
        if (missingParts != 0) search.begin()
        return PendingLoad(
            ticket = ticket,
            gameId = gameId,
            generation = gen,
            scene = sc,
            gauges = drawing,
            receiver = PictureReceiver(drawing),
            beforeTextures = textures,
            besideOld = mapChange.oldStays,
        )
    }

    @Synchronized
    fun cancelLoad(load: PendingLoad, askedMissing: Int, nowMs: Long) {
        if (loadingTicket !== load.ticket) return
        loadingTicket = null
        if (askedMissing != 0) search.end(askedMissing, askedMissing, nowMs)
    }

    // Runs on the C++ picture loader worker thread without blocking UI updates.
    fun acceptTexture(load: PendingLoad, name: String, width: Int, height: Int, tile: Int, pixels: IntArray) {
        load.receiver.accept(name, width, height, tile, pixels)
    }

    // Runs off the UI thread to build derived bitmaps (sharpened track outlines, enlarged fonts), then commits.
    fun finishLoad(load: PendingLoad, askedMissing: Int, askedChanged: Int, leftParts: Int, nowMs: Long) {
        val receiver = load.receiver
        val before = load.beforeTextures
        var all = before
        var made: Pictures? = null
        if (receiver.textures.isNotEmpty() || receiver.gone.any { it in before } || load.besideOld) {
            all = before - receiver.gone + receiver.textures
            made = Pictures(load.gauges.pictures(all))
        }
        synchronized(this) {
            if (loadingTicket !== load.ticket) return
            loadingTicket = null
            if (askedMissing != 0) search.end(askedMissing, leftParts and askedMissing, nowMs)
            if ((leftParts and askedChanged) != 0) repainting.again()
            textures = if (search.complete && load.gauges.changing == 0) all.filterKeys(load.gauges::stays) else all
            val allScene = (leftParts and load.gauges.ofScene) == 0
            if (made != null || mapChange.oldStays) {
                mapChange.loaded(made ?: Pictures(textures), allScene, search.discToCome)?.let {
                    pictures = it
                    stream.clearBitmapCache()
                    revision++
                }
            }
        }
    }

    @Synchronized
    fun render(viewWidth: Int, viewHeight: Int, barHeight: Int): Pair<ByteArray, Int> {
        GamePanel.bind(this)
        stream.reset()
        val drawing = gauges ?: return stream.bytes() to stream.size
        val contentHeight = (viewHeight - barHeight).coerceAtLeast(1)
        val fit = GamePanelFit(viewWidth, contentHeight)
        lastFit = fit
        lastBarHeight = barHeight

        val canvas = Canvas(stream)

        // Draw the bar background continuation above the gauges area, matching Android's GamePanelView.groundAbove.
        if (barHeight > 0) {
            canvas.save()
            canvas.clipRect(0f, 0f, viewWidth.toFloat(), barHeight.toFloat())
            canvas.translate(0f, barHeight.toFloat())
            drawInUnits(canvas, fit, -barHeight.toFloat(), 0f) { with(drawing) { ground() } }
            canvas.restore()
        }

        // Draw the gauges page below the bar.
        canvas.save()
        canvas.translate(0f, barHeight.toFloat())
        canvas.clipRect(0f, 0f, viewWidth.toFloat(), contentHeight.toFloat())
        drawInUnits(canvas, fit, 0f, contentHeight.toFloat()) {
            with(drawing) {
                ground()
                places.clear()
                draw(frame)
            }
        }
        canvas.restore()

        return stream.bytes() to stream.size
    }

    private inline fun drawInUnits(canvas: Canvas, fit: GamePanelFit, from: Float, to: Float, content: Pen.() -> Unit) {
        canvas.save()
        canvas.translate(fit.offsetX, fit.offsetY)
        canvas.scale(fit.scale, fit.scale)
        pen.canvas = canvas
        pen.pictures = pictures
        pen.gameFont = gauges?.gameFont
        pen.left = fit.left
        pen.top = fit.y(from)
        pen.right = fit.right
        pen.bottom = fit.y(to)
        pen.discToCome = discToCome
        pen.content()
        canvas.restore()
    }

    fun renderBytes(viewWidth: Int, viewHeight: Int, barHeight: Int): ByteArray {
        val (bytes, len) = render(viewWidth, viewHeight, barHeight)
        return if (len == bytes.size) bytes else bytes.copyOf(len)
    }

    @Synchronized
    fun tap(viewX: Float, viewY: Float, held: Boolean): Boolean {
        GamePanel.bind(this)
        if (gauges == null || viewY < lastBarHeight) return false
        val handled = pen.tap(lastFit.x(viewX), lastFit.y(viewY - lastBarHeight), held)
        if (handled) revision++
        return handled
    }
}
