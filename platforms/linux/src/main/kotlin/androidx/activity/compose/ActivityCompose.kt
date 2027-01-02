// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.activity.compose

import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.OnBackPressedDispatcher
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.compose.runtime.*

@Composable
fun BackHandler(enabled: Boolean = true, onBack: () -> Unit) {
    val act by rememberUpdatedState(onBack)
    val callback = remember { object : OnBackPressedCallback(enabled) { override fun handleOnBackPressed() = act() } }
    SideEffect { callback.isEnabled = enabled }
    DisposableEffect(callback) {
        OnBackPressedDispatcher.shared.addCallback(callback)
        onDispose { callback.remove() }
    }
}

object LocalActivityResultRegistryOwner {
    private val local = compositionLocalOf<ActivityResultRegistryOwner?> { com.armsx2.linux.FilePicker }
    val current: ActivityResultRegistryOwner? @Composable get() = local.current
    infix fun provides(owner: ActivityResultRegistryOwner) = local provides owner
}

val LocalActivity: ProvidableCompositionLocal<android.app.Activity?> = staticCompositionLocalOf { null }

@Composable
fun <I, O> rememberLauncherForActivityResult(contract: ActivityResultContract<I, O>, onResult: (O) -> Unit): ActivityResultLauncher<I> {
    val cb by rememberUpdatedState(onResult)
    val owner = LocalActivityResultRegistryOwner.current
    return remember(owner) { (owner ?: com.armsx2.linux.FilePicker).activityResultRegistry.register("", contract) { r: O -> cb(r) } }
}

/** Only an activity's onCreate calls this, and the host never runs one. */
fun ComponentActivity.setContent(parent: CompositionContext? = null, content: @Composable () -> Unit) {}
