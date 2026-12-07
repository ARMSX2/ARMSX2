// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat

/** Whether the app holds [permission]. */
internal fun permissionGranted(context: Context, permission: String): Boolean =
    ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED

/**
 * Asks for [permission] where it is not held yet, then calls back with whether it is. Calls back
 * at once where there is nothing to ask. The microphone (Audio) and the EyeToy's camera (Controls)
 * ask through this.
 */
@Composable
internal fun rememberPermissionAccess(permission: String): (onResult: (Boolean) -> Unit) -> Unit {
    val context = LocalContext.current
    // The callback waiting for the system's answer. Not state: holding it must not compose again.
    val waiting = remember { arrayOfNulls<(Boolean) -> Unit>(1) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        val callback = waiting[0]
        waiting[0] = null
        callback?.invoke(granted)
    }
    return remember(context, launcher, permission) {
        { onResult ->
            if (permissionGranted(context, permission)) {
                onResult(true)
            } else {
                waiting[0] = onResult
                runCatching { launcher.launch(permission) }.onFailure {
                    waiting[0] = null
                    onResult(false)
                }
            }
        }
    }
}

/**
 * Android's page for this app, where a permission is given once its prompt has been dismissed
 * twice: Android stops showing the prompt after that.
 */
internal fun openAppSettings(context: Context) {
    runCatching {
        context.startActivity(
            Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", context.packageName, null))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        )
    }
}
