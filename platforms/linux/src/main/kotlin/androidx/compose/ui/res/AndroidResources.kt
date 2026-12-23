// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.compose.ui.res

import androidx.compose.runtime.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.painter.*
import androidx.compose.ui.graphics.vector.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import java.io.File
import java.util.concurrent.ConcurrentHashMap

private val pictures = ConcurrentHashMap<File, ImageBitmap>()

@Composable
fun painterResource(id: Int): Painter {
    val file = LocalContext.current.resources.file(id) ?: return remember { ColorPainter(Color.Transparent) }
    if (file.extension == "xml") {
        val density = LocalDensity.current
        // Android's vector files, less what only its own tools read.
        val image = remember(id, density) { file.inputStream().use { loadXmlImageVector(org.xml.sax.InputSource(it), density) } }
        return rememberVectorPainter(image)
    }
    return remember(id) { BitmapPainter(pictures.getOrPut(file) { org.jetbrains.skia.Image.makeFromEncoded(file.readBytes()).toComposeImageBitmap() }) }
}

@Composable
fun stringResource(id: Int): String = LocalContext.current.resources.getString(id)
