// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package coil.size

enum class Precision(internal val real: coil3.size.Precision) {
    EXACT(coil3.size.Precision.EXACT), INEXACT(coil3.size.Precision.INEXACT), AUTOMATIC(coil3.size.Precision.INEXACT)
}
