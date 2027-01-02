// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.InputDevice
import android.view.KeyEvent
import org.jetbrains.skia.ColorAlphaType
import org.jetbrains.skia.ColorSpace
import org.jetbrains.skia.ColorType
import org.jetbrains.skia.Image
import org.jetbrains.skia.ImageInfo
import java.io.File
import java.nio.ByteBuffer
import java.nio.file.Files
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

/** The program's side of the bridge: a UI thread, a thread that presents, and a controller. */
class FakeHost(val root: File, val w: Int = 1280, val h: Int = 720, library: Boolean = true, resumeState: String = "") {
    private val pixels = ByteBuffer.allocateDirect(w * h * 4)
    @Volatile private var lastFrame = System.nanoTime()
    @Volatile private var asked = false
    /** Pictures drawn so far. */
    @Volatile var frames = 0
        private set
    val problems = java.util.concurrent.CopyOnWriteArrayList<Throwable>()
    private val lock = Object()

    init {
        val ui = File(root, "ui-package").apply { mkdirs() }
        val app = File(System.getProperty("test.app"))
        fun link(name: String, to: File) = Files.createSymbolicLink(File(ui, name).toPath(), to.toPath())
        link("res", File(app, "main/res"))
        link("assets", File(app, "main/assets"))
        link("fonts", File(System.getProperty("test.fonts")))
        Fonts.system = "/none"
        FakeCore.onInvalidate = { synchronized(lock) { asked = true; lock.notifyAll() } }
        android.os.Looper.onFailure = java.util.function.Consumer { problems += it }
        thread("GS") { present() }
        thread("UI") { HostBridge.run(root.path, "", ui.path, w, h, 60f, library, resumeState) }
        HostBridge.onDevice(3, "Test pad", 0x45e, 0x28e, false, true)
        kr.co.iefriends.pcsx2.NativeApp.hasNoNativeBinary = false
        waitFor("the first frame") { FakeCore.calls.any { it.startsWith("setVisible") || it == "invalidate()" } }
    }

    private fun thread(name: String, f: () -> Unit) = Thread { try { f() } catch (t: Throwable) { t.printStackTrace(); problems += t } }.apply { this.name = name; isDaemon = true; start() }

    private fun present() {
        while (true) {
            synchronized(lock) { while (!asked) lock.wait(); asked = false }
            if (synchronized(pixels) { HostBridge.softwareDraw(pixels, w, h, w * 4) }) { lastFrame = System.nanoTime(); frames++ }
            Thread.sleep(8)
            HostBridge.onPresented(System.nanoTime())
        }
    }

    fun <T> onUi(f: () -> T): T {
        val r = CompletableFuture<T>()
        android.os.Handler(android.os.Looper.getMainLooper()).post { try { r.complete(f()) } catch (t: Throwable) { r.completeExceptionally(t) } }
        return r.get(20, TimeUnit.SECONDS)
    }

    fun waitFor(what: String, seconds: Int = 20, test: () -> Boolean) {
        val end = System.nanoTime() + seconds * 1_000_000_000L
        while (!test()) {
            problems.firstOrNull()?.let { throw AssertionError("the UI thread died", it) }
            check(System.nanoTime() < end) { "gave up waiting for $what; last calls ${FakeCore.calls.takeLast(12)}" }
            Thread.sleep(20)
        }
    }

    /** Until nothing has been drawn for a moment, or it will not stop moving. */
    fun settle() {
        val end = System.nanoTime() + 3_000_000_000L
        repeat(2) { onUi {}; Thread.sleep(60) }
        while (System.nanoTime() < end && System.nanoTime() - lastFrame < 300_000_000L) Thread.sleep(20)
        problems.firstOrNull()?.let { throw AssertionError("the UI thread died", it) }
    }

    fun press(key: Int) {
        HostBridge.onKey(3, InputDevice.SOURCE_GAMEPAD, key, 0, true, 0)
        Thread.sleep(40)
        HostBridge.onKey(3, InputDevice.SOURCE_GAMEPAD, key, 0, false, 0)
        settle()
    }
    /** Presses without waiting for the picture. */
    fun hammer(key: Int, times: Int) = repeat(times) {
        HostBridge.onKey(3, InputDevice.SOURCE_GAMEPAD, key, 0, true, 0)
        HostBridge.onKey(3, InputDevice.SOURCE_GAMEPAD, key, 0, false, 0)
        Thread.sleep(15)
    }
    fun touch(x: Float, y: Float) {
        HostBridge.onPointer(0, 0, x, y, true, 0, 0f)
        Thread.sleep(50)
        HostBridge.onPointer(2, 0, x, y, true, 0, 0f)
        settle()
    }
    /** How opaque the picture is at a point, 0 to 255. */
    fun alpha(x: Int, y: Int): Int = synchronized(pixels) { pixels.get((y * w + x) * 4 + 3).toInt() and 255 }

    val confirm = KeyEvent.KEYCODE_BUTTON_A
    val back = KeyEvent.KEYCODE_BUTTON_B

    fun picture(name: String) {
        val bytes = ByteArray(w * h * 4)
        synchronized(pixels) { pixels.duplicate().rewind().get(bytes) }
        val image = Image.makeRaster(ImageInfo(w, h, ColorType.RGBA_8888, ColorAlphaType.PREMUL, ColorSpace.sRGB), bytes, w * 4)
        File(System.getProperty("test.pictures")).apply { mkdirs() }.resolve("$name.png").writeBytes(image.encodeToData()!!.bytes)
    }

    fun exit() { HostBridge.requestExit() }
}
