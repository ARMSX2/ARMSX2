package com.armsx2.ui.ps2

import android.content.Context
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.viewinterop.AndroidView
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import java.io.File

/** PS2 Mode in place of the whole frontend. Back is the console's Circle. */
@Composable
fun Ps2Screen() {
    val context = LocalContext.current
    val boot = Ps2Mode.bootCount.intValue
    val bios = remember(boot) { activeBiosFile(context) }
    BackHandler(enabled = true) { Ps2Input.press(Ps2Button.CIRCLE) }
    if (bios == null) {
        LaunchedEffect(boot) {
            Toast.makeText(context, I18n.get("ps2.needsBios"), Toast.LENGTH_LONG).show()
            Ps2Mode.exit()
        }
        return
    }
    key(boot) {
        AndroidView(
            factory = { ctx -> Ps2View(ctx, bios, onExit = { Ps2Mode.exit() }) },
            modifier = Modifier.fillMaxSize().background(Color.Black),
        )
    }
}

/**
 * The BIOS the console boots: the chosen one in the app's BIOS folder, else the first file there
 * that reads as a PS2 BIOS.
 */
internal fun activeBiosFile(context: Context): File? {
    val dir = MainActivityRuntime.internalBiosDir(context)
    val chosen = MainActivityRuntime.bios.value?.takeIf { it.isNotEmpty() }?.let { File(dir, File(it).name) }
    if (chosen != null && chosen.isFile) return chosen
    return dir.listFiles()?.firstOrNull { it.isFile && it.length() >= 4L * 1024 * 1024 && Ps2Bios.open(it) != null }
}
