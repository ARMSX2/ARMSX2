// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package coil

import android.content.Context
import coil.request.ImageRequest
import coil.request.ImageResult
import coil.request.toResult

/** The app's Coil 2 calls, carried out by Coil 3. */
class ImageLoader(context: Context? = null) {
    val diskCache get() = com.armsx2.linux.Images.loader.diskCache
    suspend fun execute(request: ImageRequest): ImageResult = com.armsx2.linux.Images.loader.execute(request.real).toResult()
    fun enqueue(request: ImageRequest) { com.armsx2.linux.Images.loader.enqueue(request.real) }
}

private val shared = ImageLoader()
val Context.imageLoader: ImageLoader get() = shared

object Coil {
    fun imageLoader(context: Context): ImageLoader = context.imageLoader
}
