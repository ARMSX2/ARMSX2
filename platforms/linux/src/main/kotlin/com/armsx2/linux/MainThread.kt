// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.CancellableContinuation
import kotlinx.coroutines.Delay
import kotlinx.coroutines.DisposableHandle
import kotlinx.coroutines.InternalCoroutinesApi
import kotlinx.coroutines.MainCoroutineDispatcher
import kotlinx.coroutines.internal.MainDispatcherFactory
import kotlin.coroutines.CoroutineContext

/** Coroutines on the UI thread, which is Compose's thread and Android's main thread too. */
@OptIn(InternalCoroutinesApi::class)
internal class MainThread(private val now: Boolean) : MainCoroutineDispatcher(), Delay {
    private val main by lazy { Handler(Looper.getMainLooper()) }
    override val immediate: MainCoroutineDispatcher get() = if (now) this else NOW
    override fun isDispatchNeeded(context: CoroutineContext) = !now || !main.looper.isCurrentThread
    override fun dispatch(context: CoroutineContext, block: Runnable) { main.post(block) }

    override fun scheduleResumeAfterDelay(timeMillis: Long, continuation: CancellableContinuation<Unit>) {
        val r = Runnable { with(continuation) { resumeUndispatched(Unit) } }
        main.postDelayed(r, timeMillis)
        continuation.invokeOnCancellation { main.removeCallbacks(r) }
    }
    override fun invokeOnTimeout(timeMillis: Long, block: Runnable, context: CoroutineContext): DisposableHandle {
        main.postDelayed(block, timeMillis)
        return DisposableHandle { main.removeCallbacks(block) }
    }
    override fun toString() = if (now) "Main.immediate" else "Main"

    companion object { val NOW = MainThread(true) }
}

/** How coroutines find Dispatchers.Main: named in META-INF/services. */
@OptIn(InternalCoroutinesApi::class)
class MainThreadFactory : MainDispatcherFactory {
    override val loadPriority get() = 0
    override fun createDispatcher(allFactories: List<MainDispatcherFactory>): MainCoroutineDispatcher = MainThread(false)
}
