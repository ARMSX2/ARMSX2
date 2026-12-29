package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.platform.LocalContext
import kotlinx.coroutines.launch
import com.armsx2.DriverUpdateOffer
import com.armsx2.i18n.I18n

/**
 * The driver offer after an app update ([DriverUpdateOffer]) in the console's dialog: what is
 * offered and what is in use now, Download or Not now; the console's bar while it installs (it
 * cannot be stopped halfway); then that it is installed, or that it failed with Retry.
 */
@Composable
internal fun Ps2DriverOffer() {
    val offer = DriverUpdateOffer.pending.value.takeIf { com.armsx2.bugreport.BugReport.bootFailure == null }
    val context = LocalContext.current
    val c = Ps2Ui.controller
    LaunchedEffect(offer?.stage, offer?.pack) {
        val o = offer ?: return@LaunchedEffect
        when (o.stage) {
            DriverUpdateOffer.Stage.Offer, DriverUpdateOffer.Stage.Failed -> {
                val pack = o.pack
                val megabytes = pack.sizeBytes / (1024.0 * 1024.0)
                val detail = listOf(pack.source, pack.tagName, if (pack.sizeBytes > 0) "%.0f MB".format(megabytes) else "")
                    .filter(String::isNotBlank).joinToString("  ")
                val message = buildList {
                    add(I18n.get(if (o.upgrade) "driverOffer.title.update" else "driverOffer.title.switch"))
                    add(I18n.get(if (o.upgrade) "driverOffer.body.update" else "setup.step.driver.description"))
                    add(I18n.get("driverOffer.current").format(o.currentName ?: I18n.get("setup.gpuDriver.default.sublabel")))
                    add(pack.title.ifBlank { pack.assetName })
                    if (detail.isNotBlank()) add(detail)
                    if (o.stage == DriverUpdateOffer.Stage.Failed) add(I18n.get("setup.driver.failed"))
                    if (o.mali) add(I18n.get("setup.driver.mali.note"))
                    add(I18n.get("setup.driver.skipHint"))
                }.joinToString("\n")
                c.dialog = Ps2Controller.Dialog(
                    message,
                    listOf(
                        Ps2Option(I18n.get(if (o.stage == DriverUpdateOffer.Stage.Failed) "setup.driver.retry" else "setup.driver.download")) { DriverUpdateOffer.install(context) },
                        Ps2Option(I18n.get("driverOffer.notNow")) { DriverUpdateOffer.decline() },
                    ),
                    focus = 0,
                    onDismiss = { DriverUpdateOffer.decline() },
                )
            }
            DriverUpdateOffer.Stage.Installing -> {
                val p = c.startProgress(I18n.get("setup.driver.installing") + "\n" + o.pack.title.ifBlank { o.pack.assetName })
                try {
                    androidx.compose.runtime.snapshotFlow { DriverUpdateOffer.pending.value?.stage }
                        .collect { if (it != DriverUpdateOffer.Stage.Installing) throw kotlinx.coroutines.CancellationException() }
                } finally {
                    c.finish(p)
                }
            }
            DriverUpdateOffer.Stage.Installed -> {
                c.dialog = Ps2Controller.Dialog(
                    I18n.get("setup.driver.installed"),
                    listOf(Ps2Option(I18n.get("action.ok")) { DriverUpdateOffer.close() }),
                    onDismiss = { DriverUpdateOffer.close() },
                )
            }
        }
    }
}

/**
 * The app's passing notes while PS2 Mode's screens are up (welcome back, a friend coming online, a
 * remote-play player joining or leaving), as PS2 Mode's notices rather than their own banners.
 */
@Composable
internal fun Ps2BannerNotices() {
    val welcomeToken = com.armsx2.ui.WelcomeBanner.token.intValue
    LaunchedEffect(welcomeToken) {
        val text = com.armsx2.ui.WelcomeBanner.text.value ?: return@LaunchedEffect
        com.armsx2.ui.WelcomeBanner.text.value = null
        Ps2Notices.show(text)
    }
    val friend = com.armsx2.DiscordPresence.justOnline.value
    LaunchedEffect(friend) {
        val f = friend ?: return@LaunchedEffect
        com.armsx2.DiscordPresence.justOnline.value = null
        Ps2Notices.show(f.name + "  " + I18n.get("friends.nowOnline"))
    }
    val rp = com.armsx2.remoteplay.RemotePlayHost.notice.value
    LaunchedEffect(rp) {
        val n = rp ?: return@LaunchedEffect
        com.armsx2.remoteplay.RemotePlayHost.clearNotice(n)
        Ps2Notices.show(I18n.get(if (n.joined) "remoteplay.notice.joined" else "remoteplay.notice.left").format(n.name))
    }
}

/**
 * A shader preset's parameters ([com.armsx2.ui.common.ShaderParamsEditor]) as one of PS2 Mode's
 * lists of rows: Reset all, Save as a preset (named on the keyboard), then each parameter with its
 * value, moved along its range with Left and Right as the game shows the change behind; the
 * captions packs put between them stay as notes. The editor's own state, so it saves to the same
 * tier, as it does from the settings and the pause menu.
 */
@Composable
internal fun Ps2ShaderParams() {
    val editor = com.armsx2.ui.common.ShaderParamsEditor
    val req = editor.request.value
    val c = Ps2Ui.controller
    val context = LocalContext.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    LaunchedEffect(req?.preset) {
        val r = req ?: run {
            val at = c.levels.indexOfFirst { it.node.key == SHADER_KEY }
            if (at >= 0) c.closeTo(at)
            return@LaunchedEffect
        }
        val list = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { com.armsx2.ShaderParams.read(r.preset) }
        editor.setParams(list)
        val title = I18n.get("renderer.shaderChain.params.label")
        val reset = I18n.get("renderer.shaderChain.params.resetAll")
        val resetAsk = I18n.get("renderer.shaderChain.params.resetAll.confirmTitle") + "\n" + I18n.get("renderer.shaderChain.params.resetAll.confirmBody")
        val saveAs = I18n.get("renderer.shaderChain.params.saveAs")
        val replaceAsk = I18n.get("memcard.import.clash.title") + "\n" + I18n.get("renderer.shaderChain.params.replaceBody")
        val name = I18n.get("renderer.shaderChain.params.namePlaceholder")
        val empty = I18n.get("renderer.shaderChain.params.empty")
        if (c.levels.none { it.node.key == SHADER_KEY }) {
            c.open(
                Ps2Node.Folder(SHADER_KEY, title, sub = java.io.File(r.preset).nameWithoutExtension, layout = Ps2Layout.ROWS, live = true, onClose = { editor.close() }) {
                    val params = editor.params.value.orEmpty()
                    buildList {
                        add(Ps2Node.Action("shader.reset", reset) {
                            if (editor.overrides.value.isNotEmpty()) c.ask(resetAsk, yes = I18n.get("action.reset")) { editor.resetAll() }
                        })
                        add(Ps2Node.Action("shader.save", saveAs) {
                            if (editor.overrides.value.isEmpty()) return@Action
                            c.type(name) { typed ->
                                val n = typed.trim()
                                if (n.isEmpty()) return@type
                                fun save() = scope.launch {
                                    val path = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
                                        com.armsx2.ShaderParams.savePreset(context, n, r.preset, editor.overrides.value)
                                    }
                                    if (path != null) {
                                        r.onPresetSaved(path)
                                        editor.close()
                                    }
                                }
                                scope.launch {
                                    val taken = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
                                        com.armsx2.ShaderParams.isPresetNameTaken(context, n)
                                    }
                                    if (taken) c.ask(replaceAsk.format(n), yes = I18n.get("memcard.import.replace")) { save() } else save()
                                }
                            }
                        })
                        if (params.none { it.isAdjustable }) add(Ps2Node.Line("shader.empty", empty, Ps2LineStyle.DIM))
                        for (p in params) {
                            if (!p.isAdjustable) {
                                add(Ps2Node.Line("shader.caption.${p.name}", p.description.trim().trim(':').trim(), Ps2LineStyle.DIM))
                                continue
                            }
                            add(
                                Ps2Node.Setting(
                                    "shader.param.${p.name}", p.description.ifBlank { p.name },
                                    Ps2Editor.Range(p.minimum, p.maximum, p.step.takeIf { it > 0f } ?: ((p.maximum - p.minimum) / 40f), { editor.valueOf(p) }, { v ->
                                        val next = p.valueAt(p.indexOf(v))
                                        editor.commit(if (p.isInitial(next)) editor.overrides.value - p.name else editor.overrides.value + (p.name to next))
                                    }) { p.format(it) },
                                    { p.format(editor.valueOf(p)) },
                                    mark = if (p.name in editor.overrides.value) 2 else 0,
                                    options = listOf(Ps2Option(I18n.get("action.reset")) { editor.commit(editor.overrides.value - p.name) }),
                                ),
                            )
                        }
                    }
                },
            )
        }
    }
}

private const val SHADER_KEY = "shaderparams"
