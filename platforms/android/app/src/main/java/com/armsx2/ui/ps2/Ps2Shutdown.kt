package com.armsx2.ui.ps2

import android.graphics.Matrix
import android.graphics.SurfaceTexture
import android.media.AudioAttributes
import android.media.MediaPlayer
import android.net.Uri
import android.view.Surface
import android.view.TextureView
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.viewinterop.AndroidView
import com.armsx2.LibraryMusic
import com.armsx2.R
import kotlinx.coroutines.delay

/**
 * Leaving PS2 Mode the way a console is switched between systems: the PS2's screen goes dark as
 * it does when it powers off, a moment of black, then ARMSX2's own intro, and the library comes up
 * after it, as the app starts. [start] runs it; the overlay ([Ps2ShutdownOverlay]) sits above every
 * screen, so it stays up while PS2 Mode ends behind it.
 */
object Ps2Shutdown {
    val running = mutableStateOf(false)

    fun start() {
        if (running.value) return
        running.value = true
        // The menu's music fades as its screen goes dark.
        Ps2Music.stop()
    }
}

/** The leaving sequence, over everything while it runs. Hosted once, by WindowImpl. */
@Composable
fun Ps2ShutdownOverlay() {
    if (!Ps2Shutdown.running.value) return
    val context = LocalContext.current.applicationContext
    val dark = remember { Animatable(0f) }
    var intro by remember { mutableStateOf(false) }
    var introDone by remember { mutableStateOf(false) }

    // The pad does nothing to the menu going dark behind it.
    DisposableEffect(Unit) {
        Ps2Input.clear()
        onDispose { Ps2Input.clear() }
    }
    LaunchedEffect(Unit) {
        dark.animateTo(1f, tween(1300, easing = FastOutSlowInEasing))
        // Black: PS2 Mode ends behind it, and the library is there when the intro is over.
        Ps2Mode.exit()
        delay(700)
        intro = true
    }
    LaunchedEffect(introDone) {
        if (!introDone) return@LaunchedEffect
        // The library's music comes in after the intro, as at startup.
        LibraryMusic.start(context)
        dark.animateTo(0f, tween(700, easing = FastOutSlowInEasing))
        Ps2Shutdown.running.value = false
    }

    Box(
        Modifier
            .fillMaxSize()
            .graphicsLayer { alpha = dark.value }
            .background(Color.Black)
            .pointerInput(Unit) { detectTapGestures { if (intro) introDone = true } },
    ) {
        if (intro && !introDone) Ps2IntroVideo { introDone = true }
    }
}

/**
 * ARMSX2's intro, as BootSplashActivity plays it at launch: the bundled one cropped to fill the
 * screen, or the player's own shown whole.
 */
@Composable
private fun Ps2IntroVideo(onDone: () -> Unit) {
    var player by remember { mutableStateOf<MediaPlayer?>(null) }
    // Never stuck on black: a video that will not play, or one that runs long, ends anyway.
    LaunchedEffect(Unit) {
        delay(12_000)
        onDone()
    }
    DisposableEffect(Unit) {
        onDispose {
            runCatching { player?.release() }
            player = null
        }
    }
    AndroidView(
        modifier = Modifier.fillMaxSize(),
        factory = { ctx ->
            TextureView(ctx).apply {
                surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                    override fun onSurfaceTextureAvailable(st: SurfaceTexture, width: Int, height: Int) {
                        val custom = com.armsx2.BootIntro.customFile(ctx).takeIf { it.length() > 0L }
                        val view = this@apply
                        runCatching {
                            player = MediaPlayer().apply {
                                setAudioAttributes(
                                    AudioAttributes.Builder()
                                        .setUsage(AudioAttributes.USAGE_MEDIA)
                                        .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                                        .build(),
                                )
                                if (custom != null) setDataSource(custom.absolutePath)
                                else setDataSource(ctx, Uri.parse("android.resource://${ctx.packageName}/${R.raw.boot_intro}"))
                                setSurface(Surface(st))
                                isLooping = false
                                setOnPreparedListener {
                                    scale(view, it, width, height, fill = custom == null)
                                    start()
                                }
                                setOnCompletionListener { onDone() }
                                setOnErrorListener { _, _, _ ->
                                    onDone()
                                    true
                                }
                                prepareAsync()
                            }
                        }.onFailure { onDone() }
                    }

                    override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, width: Int, height: Int) {
                        val custom = com.armsx2.BootIntro.customFile(context).takeIf { it.length() > 0L }
                        player?.let { scale(this@apply, it, width, height, fill = custom == null) }
                    }

                    override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean = true

                    override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}
                }
            }
        },
    )
}

/** Fill the view and crop the overflow ([fill]), or fit inside it, about the centre. */
private fun scale(view: TextureView, mp: MediaPlayer, viewWidth: Int, viewHeight: Int, fill: Boolean) {
    val videoWidth = mp.videoWidth.takeIf { it > 0 } ?: return
    val videoHeight = mp.videoHeight.takeIf { it > 0 } ?: return
    if (viewWidth <= 0 || viewHeight <= 0) return
    val w = viewWidth.toFloat() / videoWidth
    val h = viewHeight.toFloat() / videoHeight
    val s = if (fill) maxOf(w, h) else minOf(w, h)
    view.setTransform(
        Matrix().apply {
            setScale(videoWidth * s / viewWidth, videoHeight * s / viewHeight, viewWidth / 2f, viewHeight / 2f)
        },
    )
}
