// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.activity.result

import android.content.Intent
import androidx.activity.result.contract.ActivityResultContract
import androidx.core.app.ActivityOptionsCompat

class ActivityResult(val resultCode: Int, val data: Intent?)

interface ActivityResultRegistryOwner { val activityResultRegistry: ActivityResultRegistry }

abstract class ActivityResultRegistry {
    private var code = 0
    private val pending = HashMap<Int, (Any?) -> Unit>()
    abstract fun <I, O> onLaunch(requestCode: Int, contract: ActivityResultContract<I, O>, input: I, options: ActivityOptionsCompat?)

    @Suppress("UNCHECKED_CAST")
    fun <I, O> register(key: String, contract: ActivityResultContract<I, O>, cb: (O) -> Unit) = ActivityResultLauncher<I> { input, options ->
        val request = ++code
        pending[request] = { cb(it as O) }
        onLaunch(request, contract, input, options)
    }

    fun <O> dispatchResult(requestCode: Int, result: O): Boolean {
        val cb = pending.remove(requestCode) ?: return false
        cb(result)
        return true
    }
}

class ActivityResultLauncher<I>(private val go: (I, ActivityOptionsCompat?) -> Unit) {
    fun launch(input: I, options: ActivityOptionsCompat? = null) = go(input, options)
    fun unregister() {}
}
