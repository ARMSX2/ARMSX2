// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package coil.request

import android.content.Context
import android.graphics.Bitmap
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.Drawable
import coil.size.Precision
import coil3.PlatformContext
import coil3.request.crossfade
import coil3.toBitmap

enum class CachePolicy(internal val real: coil3.request.CachePolicy) {
    ENABLED(coil3.request.CachePolicy.ENABLED), DISABLED(coil3.request.CachePolicy.DISABLED),
    READ_ONLY(coil3.request.CachePolicy.READ_ONLY), WRITE_ONLY(coil3.request.CachePolicy.WRITE_ONLY),
}

sealed class ImageResult { abstract val drawable: Drawable? }
class SuccessResult(override val drawable: Drawable) : ImageResult()
class ErrorResult(override val drawable: Drawable?, val throwable: Throwable) : ImageResult()

internal fun coil3.request.ImageResult.toResult(): ImageResult = when (this) {
    is coil3.request.SuccessResult -> SuccessResult(BitmapDrawable(null, Bitmap(image.toBitmap())))
    is coil3.request.ErrorResult -> ErrorResult(null, throwable)
}

class ImageRequest internal constructor(internal val real: coil3.request.ImageRequest) {
    class Builder(private val context: Context) {
        private val b = coil3.request.ImageRequest.Builder(PlatformContext.INSTANCE)
        fun data(x: Any?) = apply { b.data(com.armsx2.linux.Images.source(context, x)) }
        fun crossfade(on: Boolean) = apply { b.crossfade(on) }
        fun crossfade(ms: Int) = apply { b.crossfade(ms) }
        fun allowHardware(on: Boolean) = this
        fun size(n: Int) = apply { b.size(n) }
        fun size(w: Int, h: Int) = apply { b.size(w, h) }
        fun precision(p: Precision) = apply { b.precision(p.real) }
        fun memoryCachePolicy(p: CachePolicy) = apply { b.memoryCachePolicy(p.real) }
        fun diskCachePolicy(p: CachePolicy) = apply { b.diskCachePolicy(p.real) }
        fun networkCachePolicy(p: CachePolicy) = apply { b.networkCachePolicy(p.real) }
        fun memoryCacheKey(k: String?) = apply { b.memoryCacheKey(k) }
        fun diskCacheKey(k: String?) = apply { b.diskCacheKey(k) }
        fun placeholderMemoryCacheKey(k: String?) = apply { b.placeholderMemoryCacheKey(k) }
        /** For Android's own views, which are not here. */
        fun target(onStart: (Drawable?) -> Unit = {}, onError: (Drawable?) -> Unit = {}, onSuccess: (Drawable) -> Unit = {}) = this
        fun build() = ImageRequest(b.build())
    }
}
