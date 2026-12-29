// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.util

class SparseArray<E> {
    private val map = HashMap<Int, E>()

    operator fun get(key: Int): E? = map[key]

    fun put(key: Int, value: E) {
        map[key] = value
    }

    fun clear() = map.clear()
}
