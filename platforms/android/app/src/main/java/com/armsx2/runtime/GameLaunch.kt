// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import android.net.Uri
import com.armsx2.GameInfo
import com.armsx2.LaunchExtras
import com.armsx2.bugreport.BootAction
import com.armsx2.data.library.FileProblem
import com.armsx2.data.library.LaunchFiles
import com.armsx2.i18n.I18n
import kr.co.iefriends.pcsx2.NativeApp

/** The accepted request survives the return to the library. A different selection starts fresh. */
internal data class GameLaunch(
    val location: String,
    val game: GameInfo?,
    val extras: LaunchExtras.Extras?,
    val onStarted: (() -> Unit)?,
    val fastBoot: Boolean? = null,
) {
    fun retry() {
        MainActivityRuntime.launchGame(location, game, extras, fastBoot, onStarted)
    }

    fun folder(): Uri? = if (extras == null && game != null)
        LaunchFiles.libraryTree(game.uri, MainActivityRuntime.romsDirs.value) else null
}

internal fun fileProblem(code: Int): FileProblem? = when (code) {
    NativeApp.FILE_UNAVAILABLE -> FileProblem.Unavailable
    NativeApp.FILE_DENIED -> FileProblem.Denied
    NativeApp.FILE_EMPTY -> FileProblem.Empty
    NativeApp.FILE_SIZE_UNKNOWN -> FileProblem.Size
    NativeApp.FILE_UNRECOGNIZED -> FileProblem.Layout
    NativeApp.FILE_READ_FAILED -> FileProblem.Read
    else -> null
}

internal class LaunchRecovery(problem: FileProblem, request: GameLaunch?) {
    private val access = problem == FileProblem.Denied || problem == FileProblem.Unavailable
    private val tree = if (access) request?.folder() else null

    val message = when {
        tree != null && problem == FileProblem.Denied -> "boot.folderDenied"
        tree != null -> "boot.folder"
        request?.extras != null && problem == FileProblem.Unavailable -> "boot.launcher"
        else -> problem.message
    }

    fun text(): String {
        val label = tree?.let(LaunchFiles::folderName)
        return if (label == null) I18n.get(message)
        else I18n.get(message + "Named").format(label)
    }

    val actions = buildList {
        if (tree != null && request != null) {
            add(BootAction("boot.chooseFolder") { MainActivityRuntime.instance?.restoreGameFolder(tree, request) })
        }
        val choose = when (problem) {
            FileProblem.Track -> "boot.chooseTrack"
            FileProblem.Empty, FileProblem.Size, FileProblem.Read -> "boot.chooseCopy"
            else -> "boot.chooseGame"
        }
        add(BootAction(choose) { pick -> pick() })
        if (access && request != null) add(BootAction("boot.retry") { MainActivityRuntime.instance?.retryGame(request) })
    }
}
