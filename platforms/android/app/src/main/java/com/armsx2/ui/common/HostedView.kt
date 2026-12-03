package com.armsx2.ui.common

import android.view.View
import android.view.ViewGroup

/**
 * This view with no parent, for an AndroidView factory that returns a view that outlives its
 * composable (one held in state or a field). The holder of a node that has left the composition lets
 * go of its child only when the node is released, which can come after a replacement node has
 * called the factory; adding the view to the new holder then throws "The specified child already
 * has a parent". Taking it from the old holder first makes the new one the only host.
 */
fun <T : View> T.detachedFromParent(): T {
    (parent as? ViewGroup)?.removeView(this)
    return this
}
