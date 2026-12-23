// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.compose.ui.text

/** Font padding is Android's; text here never has it. */
@Suppress("FunctionName", "UNUSED_PARAMETER")
fun PlatformTextStyle(includeFontPadding: Boolean): PlatformTextStyle = PlatformTextStyle(null, null)
