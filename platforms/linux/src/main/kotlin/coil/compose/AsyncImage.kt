// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package coil.compose

import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import coil.request.ImageRequest
import coil3.compose.AsyncImagePainter
import coil3.compose.SubcomposeAsyncImageScope
import com.armsx2.linux.Images

@Composable
private fun real(model: Any?): Any? = (model as? ImageRequest)?.real ?: Images.source(LocalContext.current, model)

@Composable
fun AsyncImage(
    model: Any?, contentDescription: String?, modifier: Modifier = Modifier, placeholder: Painter? = null, error: Painter? = null, fallback: Painter? = error,
    onLoading: ((AsyncImagePainter.State.Loading) -> Unit)? = null, onSuccess: ((AsyncImagePainter.State.Success) -> Unit)? = null,
    onError: ((AsyncImagePainter.State.Error) -> Unit)? = null, alignment: Alignment = Alignment.Center, contentScale: ContentScale = ContentScale.Fit,
    alpha: Float = 1f, colorFilter: ColorFilter? = null, filterQuality: FilterQuality = FilterQuality.Low,
) = coil3.compose.AsyncImage(
    real(model), contentDescription, Images.loader, modifier, placeholder, error, fallback, onLoading, onSuccess, onError, alignment, contentScale, alpha, colorFilter, filterQuality,
)

@Composable
fun SubcomposeAsyncImage(
    model: Any?, contentDescription: String?, modifier: Modifier = Modifier,
    loading: @Composable (SubcomposeAsyncImageScope.(AsyncImagePainter.State.Loading) -> Unit)? = null,
    success: @Composable (SubcomposeAsyncImageScope.(AsyncImagePainter.State.Success) -> Unit)? = null,
    error: @Composable (SubcomposeAsyncImageScope.(AsyncImagePainter.State.Error) -> Unit)? = null,
    onLoading: ((AsyncImagePainter.State.Loading) -> Unit)? = null, onSuccess: ((AsyncImagePainter.State.Success) -> Unit)? = null,
    onError: ((AsyncImagePainter.State.Error) -> Unit)? = null, alignment: Alignment = Alignment.Center, contentScale: ContentScale = ContentScale.Fit,
    alpha: Float = 1f, colorFilter: ColorFilter? = null, filterQuality: FilterQuality = FilterQuality.Low,
) = coil3.compose.SubcomposeAsyncImage(
    real(model), contentDescription, Images.loader, modifier, loading = loading, success = success, error = error, onLoading = onLoading, onSuccess = onSuccess, onError = onError,
    alignment = alignment, contentScale = contentScale, alpha = alpha, colorFilter = colorFilter, filterQuality = filterQuality,
)
