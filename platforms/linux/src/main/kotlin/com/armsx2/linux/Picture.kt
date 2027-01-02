// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import org.jetbrains.skia.*
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicReference

/**
 * Carries the UI's picture from the UI thread, which records it, to the thread that owns the GPU, which draws it. A
 * recording is drawn once and kept, because a new image needs it again.
 */
object Picture {
    private class Recording(val picture: org.jetbrains.skia.Picture, val width: Int, val height: Int)

    private val newest = AtomicReference<Recording?>()

    // The rest belongs to the GPU's thread.
    private var shown: Recording? = null
    private var context: DirectContext? = null
    private var target: BackendRenderTarget? = null
    private var surface: Surface? = null
    private var image = 0L
    private var width = 0
    private var height = 0

    /** UI thread: this is what the screen should show now. */
    fun publish(picture: org.jetbrains.skia.Picture, w: Int, h: Int) {
        newest.getAndSet(Recording(picture, w, h))?.picture?.close()
    }

    private fun draw(canvas: Canvas, w: Int, h: Int, r: Recording) {
        canvas.clear(Color.TRANSPARENT)
        canvas.save()
        // A recording made just before a resize is stretched for the frame or two until the next one.
        if (r.width != w || r.height != h) canvas.scale(w.toFloat() / r.width, h.toFloat() / r.height)
        canvas.drawPicture(r.picture)
        canvas.restore()
    }

    /** The recording to draw, or null when the last one is still right. */
    private fun next(again: Boolean): Recording? {
        val fresh = newest.getAndSet(null)
        if (fresh != null) {
            shown?.picture?.close()
            shown = fresh
        }
        return if (fresh != null || again) shown else null
    }

    fun gpuInit(instance: Long, physicalDevice: Long, device: Long, queue: Long, family: Int, instanceProc: Long, deviceProc: Long, api: Int): Boolean = try {
        gpuShutdown(false)
        context = DirectContext.makeVulkan(instance, physicalDevice, device, queue, family, instanceProc, deviceProc, api).apply { resourceCacheLimit = 96L shl 20 }
        true
    } catch (t: Throwable) {
        android.util.Log.e("Picture", "Skia cannot use this Vulkan device", t)
        false
    }

    fun gpuDraw(vkImage: Long, format: Int, usage: Int, w: Int, h: Int): Int = try {
        val moved = vkImage != image || w != width || h != height
        val r = next(moved)
        val ctx = context
        when {
            r == null -> 0
            ctx == null -> -1
            else -> {
                if (moved || surface == null) {
                    dropSurface()
                    // Optimal tiling, in COLOR_ATTACHMENT_OPTIMAL.
                    val t = BackendRenderTarget.makeVulkan(w, h, vkImage, 0, 2, format, usage, 1, 1)
                    target = t
                    surface = Surface.makeFromBackendRenderTarget(ctx, t, SurfaceOrigin.TOP_LEFT, SurfaceColorFormat.RGBA_8888, ColorSpace.sRGB)
                    image = vkImage
                    width = w
                    height = h
                }
                val s = surface
                if (s == null) -1 else {
                    draw(s.canvas, w, h, r)
                    ctx.flushAndSubmit(s, false)
                    1
                }
            }
        }
    } catch (t: Throwable) {
        android.util.Log.e("Picture", "drawing failed", t)
        -1
    }

    private fun dropSurface() {
        surface?.close()
        target?.close()
        surface = null
        target = null
        image = 0
        width = 0
        height = 0
    }

    fun gpuShutdown(deviceLost: Boolean) {
        val ctx = context ?: return
        context = null
        if (deviceLost) ctx.abandon()
        dropSurface()
        if (!deviceLost) ctx.flush().submit(true)
        ctx.close()
    }

    /** The same picture drawn by the CPU, for renderers without Vulkan. */
    fun softwareDraw(pixels: ByteBuffer, w: Int, h: Int, stride: Int): Boolean {
        val r = next(w != width || h != height) ?: return false
        width = w
        height = h
        val info = ImageInfo(w, h, ColorType.RGBA_8888, ColorAlphaType.PREMUL, ColorSpace.sRGB)
        Surface.makeRasterDirect(info, org.jetbrains.skia.impl.BufferUtil.getPointerFromByteBuffer(pixels), stride).use { draw(it.canvas, w, h, r) }
        return true
    }
}
