package com.armsx2.ui.common

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import java.io.File

/**
 * A picked folder as a DocumentFile: a tree the system's folder picker granted, or a folder by path
 * (PS2 Mode's own browser hands those over as file Uris when it may read the storage itself).
 */
fun treeDocument(context: Context, uri: Uri): DocumentFile? =
    if (uri.scheme == "file") uri.path?.let { File(it) }?.takeIf { it.isDirectory }?.let { DocumentFile.fromFile(it) }
    else runCatching { DocumentFile.fromTreeUri(context, uri) }.getOrNull()
