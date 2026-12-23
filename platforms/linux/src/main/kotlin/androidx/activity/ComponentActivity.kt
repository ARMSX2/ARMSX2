// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.activity

import android.app.Activity
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.compose.runtime.Composable
import androidx.lifecycle.*
import androidx.lifecycle.viewmodel.CreationExtras
import kotlin.reflect.KClass

/** The base of the app's one screen: its lifecycle, its view models, its back button and its file pickers. */
open class ComponentActivity : Activity(), LifecycleOwner, ViewModelStoreOwner, HasDefaultViewModelProviderFactory, ActivityResultRegistryOwner {
    private val registry = LifecycleRegistry.createUnsafe(this).apply { currentState = Lifecycle.State.RESUMED }
    override val lifecycle: Lifecycle get() = registry
    override val viewModelStore = ViewModelStore()
    override val activityResultRegistry get() = com.armsx2.linux.FilePicker
    val onBackPressedDispatcher = OnBackPressedDispatcher.shared

    fun <I, O> registerForActivityResult(c: ActivityResultContract<I, O>, cb: (O) -> Unit): ActivityResultLauncher<I> = activityResultRegistry.register("", c, cb)

    override val defaultViewModelProviderFactory = object : ViewModelProvider.Factory {
        @Suppress("UNCHECKED_CAST")
        override fun <T : ViewModel> create(modelClass: KClass<T>, extras: CreationExtras): T {
            val made = modelClass.java.constructors.first { it.parameterCount == 0 || it.parameterCount == 1 && it.parameterTypes[0].isAssignableFrom(application.javaClass) }
            return (if (made.parameterCount == 0) made.newInstance() else made.newInstance(application)) as T
        }
    }

    @Deprecated("Use the dispatcher", level = DeprecationLevel.HIDDEN)
    override fun onBackPressed() = onBackPressedDispatcher.onBackPressed()
}

abstract class OnBackPressedCallback(var isEnabled: Boolean) {
    abstract fun handleOnBackPressed()
    fun remove() { OnBackPressedDispatcher.shared.stack -= this }
}

/** Back requests go to the newest handler that wants them. */
class OnBackPressedDispatcher private constructor() {
    internal val stack = ArrayList<OnBackPressedCallback>()
    fun addCallback(cb: OnBackPressedCallback) { stack += cb }
    fun addCallback(owner: LifecycleOwner, cb: OnBackPressedCallback) { stack += cb }
    fun hasEnabledCallbacks() = stack.any { it.isEnabled }
    fun onBackPressed() { stack.lastOrNull { it.isEnabled }?.handleOnBackPressed() }
    companion object { val shared = OnBackPressedDispatcher() }
}

fun OnBackPressedDispatcher.addCallback(owner: LifecycleOwner? = null, enabled: Boolean = true, onBackPressed: OnBackPressedCallback.() -> Unit): OnBackPressedCallback {
    val cb = object : OnBackPressedCallback(enabled) { override fun handleOnBackPressed() = onBackPressed() }
    addCallback(cb)
    return cb
}

class SystemBarStyle private constructor() {
    companion object {
        @JvmStatic fun dark(scrim: Int) = SystemBarStyle()
        @JvmStatic fun light(scrim: Int, darkScrim: Int) = SystemBarStyle()
        @JvmStatic fun auto(lightScrim: Int, darkScrim: Int, detectDarkMode: (android.content.res.Resources) -> Boolean = { true }) = SystemBarStyle()
    }
}

/** There are no system bars. */
fun ComponentActivity.enableEdgeToEdge(statusBarStyle: SystemBarStyle = SystemBarStyle.dark(0), navigationBarStyle: SystemBarStyle = SystemBarStyle.dark(0)) {}
