// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.documentfile.provider

import android.content.Context
import android.net.Uri
import java.io.File
import java.nio.file.Files

/** Every document on Linux is a plain file. */
class DocumentFile private constructor(private val f: File) {
    val name: String? get() = f.name
    val uri: Uri get() = Uri.fromFile(f)
    val type: String? get() = if (f.isDirectory) null else Files.probeContentType(f.toPath())
    val isDirectory: Boolean get() = f.isDirectory
    val isFile: Boolean get() = f.isFile
    val isVirtual: Boolean get() = false
    val parentFile: DocumentFile? get() = f.parentFile?.let(::DocumentFile)
    fun canRead() = f.canRead()
    fun canWrite() = f.canWrite()
    fun exists() = f.exists()
    fun length() = f.length()
    fun lastModified() = f.lastModified()
    fun delete() = f.deleteRecursively()
    fun renameTo(name: String) = f.renameTo(File(f.parentFile, name))
    fun listFiles(): Array<DocumentFile> = f.listFiles().orEmpty().map(::DocumentFile).toTypedArray()
    fun findFile(name: String): DocumentFile? = File(f, name).takeIf { it.exists() }?.let(::DocumentFile)
    fun createFile(mime: String, name: String): DocumentFile? = File(f, name).let { if (it.createNewFile()) DocumentFile(it) else null }
    fun createDirectory(name: String): DocumentFile? = File(f, name).let { if (it.isDirectory || it.mkdirs()) DocumentFile(it) else null }

    companion object {
        @JvmStatic fun fromTreeUri(c: Context, u: Uri): DocumentFile? = u.path?.let { DocumentFile(File(it)) }
        @JvmStatic fun fromSingleUri(c: Context, u: Uri): DocumentFile? = fromTreeUri(c, u)
        @JvmStatic fun fromFile(f: File) = DocumentFile(f)
        @JvmStatic fun isDocumentUri(c: Context, u: Uri?) = false
    }
}
