// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import android.app.Presentation
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.PixelFormat
import android.hardware.display.DisplayManager
import android.media.ImageReader
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.PixelCopy
import android.view.WindowManager
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.armsx2.EmuState
import com.armsx2.Main
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.WindowImpl
import kr.co.iefriends.pcsx2.NativeApp
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

@RunWith(AndroidJUnit4::class)
class SurfaceRecoveryTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val main = Handler(Looper.getMainLooper())

    private fun ui(block: () -> Unit) {
        var failure: Throwable? = null
        instrumentation.runOnMainSync { failure = runCatching(block).exceptionOrNull() }
        failure?.let { throw it }
    }

    private fun await(label: String, timeout: Long = 15000, ready: () -> Boolean) {
        val end = SystemClock.elapsedRealtime() + timeout
        do {
            if (ready()) return
            SystemClock.sleep(80)
        } while (SystemClock.elapsedRealtime() < end)
        error("Timed out waiting for $label")
    }

    private fun pixels(view: EmulationSurface): IntArray? {
        if (!view.holder.surface.isValid) return null
        val image = Bitmap.createBitmap(64, 36, Bitmap.Config.ARGB_8888)
        val done = CountDownLatch(1)
        var status = PixelCopy.ERROR_UNKNOWN
        PixelCopy.request(view, image, { result ->
            status = result
            done.countDown()
        }, main)
        check(done.await(3, TimeUnit.SECONDS)) { "PixelCopy callback timed out" }
        if (status != PixelCopy.SUCCESS) return null
        val pixels = IntArray(image.width * image.height)
        image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
        return pixels.takeIf { frame -> frame.any { pixel -> pixel != frame[0] } }
    }

    // The game fixture needs a moving scene. A frame counter alone can advance while
    // the wrong surface receives the image, and a single good copy can be stale.
    private fun moving(view: EmulationSurface) {
        val start = NativeApp.getPresentedFrameCount()
        var previous: IntArray? = null
        await("changing game pixels after frame $start", 30000) {
            if (NativeApp.remotePlayPaused() || NativeApp.getPresentedFrameCount() - start < 3) return@await false
            val frame = pixels(view) ?: return@await false
            val prior = previous
            previous = frame
            prior != null && frame.indices.count { prior[it] != frame[it] } >= 12
        }
    }

    private fun paused() {
        await("native and app pause") {
            NativeApp.remotePlayPaused() && MainActivityRuntime.eState.value == EmuState.PAUSED
        }
    }

    private fun menuCycles(view: EmulationSurface) {
        repeat(3) {
            ui { InGameOverlay.open() }
            paused()
            ui {
                check(WindowImpl.overlayVisible.value)
                InGameOverlay.toggle()
            }
            moving(view)
        }
    }

    @Test fun lateDestroyAndResume() {
        val game = InstrumentationRegistry.getArguments().getString("game")
        assumeTrue("Supply -e game with an accessible animated game", !game.isNullOrBlank())
        val context = instrumentation.targetContext
        val activity = instrumentation.startActivitySync(
            Intent(context, Main::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK).putExtra("game", game)
        ) as Main
        try {
            await("game launch", 60000) {
                MainActivityRuntime.eState.value == EmuState.RUNNING && NativeApp.hasActiveVM() &&
                    MainActivityRuntime.surface.value?.holder?.surface?.isValid == true
            }
            val handheld = checkNotNull(MainActivityRuntime.surface.value)
            check(EmulationSurface.output === handheld)
            moving(handheld)
            val displays = checkNotNull(context.getSystemService(DisplayManager::class.java))
            ImageReader.newInstance(960, 540, PixelFormat.RGBA_8888, 3).use { sink ->
                sink.setOnImageAvailableListener({ it.acquireLatestImage()?.close() }, main)
                val display = checkNotNull(displays.createVirtualDisplay(
                    "TV test", 960, 540, 160, sink.surface,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION or DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY,
                ))
                try {
                    for (hold in listOf(false, true)) {
                        lateinit var window: Presentation
                        lateinit var tv: EmulationSurface
                        ui {
                            window = Presentation(activity, display.display)
                            window.window?.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
                            tv = EmulationSurface(window.context, isTv = true)
                            window.setContentView(tv)
                        }
                        try {
                            ui {
                                EmulationSurface.showOn(tv)
                                window.show()
                            }
                            moving(tv)
                            ui { handheld.surfaceDestroyed(handheld.holder) }
                            moving(tv)
                            com.armsx2.config.AutoTuneStore.onDisplayScale(1)
                            await("trial scale applied to the game") {
                                val frame = tv.holder.surfaceFrame
                                minOf(frame.width(), frame.height()) == 448
                            }
                            menuCycles(tv)
                            if (hold) {
                                ui {
                                    MainActivityRuntime.userHeldPause.value = true
                                    MainActivityRuntime.pause()
                                }
                                paused()
                            }
                            ui {
                                EmulationSurface.returnFrom(tv)
                            }
                            // Queue the old owner's destroy behind the posted redelivery.
                            ui { tv.surfaceDestroyed(tv.holder) }
                            await("trial scale follows the game back") {
                                val frame = handheld.holder.surfaceFrame
                                EmulationSurface.output === handheld && minOf(frame.width(), frame.height()) == 448
                            }
                            com.armsx2.config.AutoTuneStore.onDisplayScale(-1)
                            if (hold) {
                                // Wait past the automatic resume check, including after detachment.
                                repeat(15) {
                                    SystemClock.sleep(100)
                                    assertTrue(MainActivityRuntime.userHeldPause.value && NativeApp.remotePlayPaused())
                                }
                                ui { MainActivityRuntime.resume() }
                            }
                            moving(handheld)
                        } finally {
                            ui {
                                EmulationSurface.returnFrom(tv)
                                com.armsx2.config.AutoTuneStore.onDisplayScale(-1)
                                window.dismiss()
                            }
                        }
                        menuCycles(handheld)
                    }
                } finally {
                    display.release()
                }
            }
        } finally {
            ui { MainActivityRuntime.stop() }
            await("game shutdown") { MainActivityRuntime.eState.value == EmuState.STOPPED }
        }
    }
}
