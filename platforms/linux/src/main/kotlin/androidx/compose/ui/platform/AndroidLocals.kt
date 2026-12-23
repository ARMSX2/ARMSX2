// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.compose.ui.platform

import android.content.Context
import android.content.res.Configuration
import android.view.View
import androidx.compose.runtime.*

val LocalContext: ProvidableCompositionLocal<Context> = staticCompositionLocalOf { error("no Context") }
val LocalConfiguration: ProvidableCompositionLocal<Configuration> = compositionLocalOf { error("no Configuration") }
val LocalView: ProvidableCompositionLocal<View> = staticCompositionLocalOf { error("no View") }
