// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.Context
import coil3.ImageLoader
import coil3.PlatformContext
import coil3.disk.DiskCache
import coil3.memory.MemoryCache
import coil3.network.NetworkClient
import coil3.network.NetworkFetcher
import coil3.network.NetworkHeaders
import coil3.network.NetworkRequest
import coil3.network.NetworkResponse
import coil3.network.NetworkResponseBody
import coil3.request.crossfade
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okio.Path.Companion.toOkioPath
import okio.buffer
import okio.source
import java.io.File
import java.net.HttpURLConnection
import java.net.URI

/** The image loader behind the app's covers, set up as the Android app sets up its own. */
object Images {
    lateinit var loader: ImageLoader
        private set

    fun start(context: Context) {
        val covers = File(context.cacheDir, "covers")
        loader = ImageLoader.Builder(PlatformContext.INSTANCE)
            .components { add(NetworkFetcher.Factory(networkClient = { Http })) }
            .diskCache { DiskCache.Builder().directory(covers.toOkioPath()).maxSizeBytes(100L shl 20).build() }
            // Decoded covers live outside the Java heap.
            .memoryCache { MemoryCache.Builder().maxSizeBytes(64L shl 20).build() }
            .crossfade(150)
            .build()
    }

    /** What Coil 3 reads for what the app hands Coil 2: files as files, resources as the file behind them. */
    fun source(context: Context, x: Any?): Any? = when (x) {
        is android.net.Uri -> source(context, x.toString())
        is String -> when {
            x.startsWith("file:///android_asset/") -> context.assets.file(x.removePrefix("file:///android_asset/"))
            x.startsWith("file:") -> File(android.net.Uri.parse(x).path ?: "")
            x.startsWith("/") -> File(x)
            else -> x
        }
        is Int -> context.resources.file(x)
        else -> x
    }

    private object Http : NetworkClient {
        override suspend fun <T> executeRequest(request: NetworkRequest, block: suspend (NetworkResponse) -> T): T = withContext(Dispatchers.IO) {
            val sent = System.currentTimeMillis()
            val c = URI(request.url).toURL().openConnection() as HttpURLConnection
            try {
                c.requestMethod = request.method
                c.connectTimeout = 15_000
                c.readTimeout = 30_000
                for ((k, list) in request.headers.asMap()) for (v in list) c.addRequestProperty(k, v)
                val code = c.responseCode
                val headers = NetworkHeaders.Builder().apply { for ((k, list) in c.headerFields) if (k != null) for (v in list) add(k, v) }.build()
                val body = (if (code < 400) c.inputStream else c.errorStream)?.source()?.buffer()
                block(NetworkResponse(code, sent, System.currentTimeMillis(), headers, body?.let { NetworkResponseBody(it) }))
            } finally {
                c.disconnect()
            }
        }
    }
}
