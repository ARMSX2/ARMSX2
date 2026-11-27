package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import com.armsx2.DiscordFriend
import com.armsx2.DiscordPresence
import com.armsx2.i18n.str
import com.armsx2.remoteplay.HostBrowser
import com.armsx2.remoteplay.RemotePlayHostInfo
import com.armsx2.remoteplay.RemotePlayLobby
import com.armsx2.remoteplay.RemotePlayPrefs
import com.armsx2.remoteplay.RemotePlayProtocol
import com.armsx2.remoteplay.RemotePlayViewerActivity
import com.armsx2.remoteplay.RevealMode
import kotlinx.coroutines.delay

/**
 * Friends as PS2 Mode lists: what Discord friends are, connecting and disconnecting, the two
 * switches, and who is playing now, each friend by their picture (a page shows what they are
 * playing). The same DiscordPresence the Friends screen reads.
 */
@Composable
internal fun ps2FriendsNode(): Ps2Node.Folder {
    val context = LocalContext.current
    val status by DiscordPresence.status
    val friends by DiscordPresence.friends
    val error by DiscordPresence.error
    val (on, off) = ps2OnOff()
    val title = str("friends.title")
    val unavailable = str("friends.unavailable")
    val explain = str("friends.explain")
    val connected = str("friends.connected")
    val disconnect = str("friends.disconnect")
    val connecting = str("friends.connecting")
    val connect = str("friends.connect")
    val notify = str("friends.notify")
    val notifyDesc = str("friends.notify.desc")
    val showGame = str("friends.showGame")
    val showGameDesc = str("friends.showGame.desc")
    val playingNow = str("friends.playingNow")
    val nobody = str("friends.nobody")
    val inLibrary = str("friends.inLibrary")
    val playing = str("friends.playing")

    fun friendPage(f: DiscordFriend): Ps2Node.Folder {
        val avatar = f.avatarUrl.takeIf { it.isNotBlank() }?.let { url -> Ps2Art.Image("avatar:$url") { netPicture(context, url) } }
        val cover = f.coverUrl?.let { url -> Ps2Art.Image("cover:$url") { netPicture(context, url) } }
        val doing = if (f.inLibrary) inLibrary else f.game.ifBlank { playing }
        return Ps2Node.Folder("friend:${f.name}", f.name, sub = doing, art = avatar, layout = Ps2Layout.TEXT) {
            buildList {
                avatar?.let { add(Ps2Node.Line("friend.avatar", "", Ps2LineStyle.IMAGE, it)) }
                add(Ps2Node.Line("friend.name", f.name, Ps2LineStyle.HEADING))
                add(Ps2Node.Line("friend.doing", doing, Ps2LineStyle.BODY))
                if (f.serial.isNotBlank()) add(Ps2Node.Line("friend.serial", f.serial, Ps2LineStyle.DIM))
                cover?.let { add(Ps2Node.Line("friend.cover", "", Ps2LineStyle.IMAGE, it)) }
            }
        }
    }

    return Ps2Node.Folder("friends", title, layout = Ps2Layout.ROWS, live = true) {
        buildList {
            if (!DiscordPresence.available()) {
                add(Ps2Node.Line("friends.unavailable", unavailable, Ps2LineStyle.DIM))
                return@buildList
            }
            add(Ps2Node.Line("friends.explain", explain, Ps2LineStyle.DIM))
            when (status) {
                DiscordPresence.CONNECTED -> {
                    val me = DiscordPresence.self.value
                    add(Ps2Node.Action("friends.me", me?.name ?: connected, sub = connected) {})
                    add(Ps2Node.Action("friends.disconnect", disconnect) { DiscordPresence.signOut() })
                }
                DiscordPresence.AUTHORIZING, DiscordPresence.CONNECTING -> add(Ps2Node.Line("friends.connecting", connecting, Ps2LineStyle.BODY))
                else -> add(Ps2Node.Action("friends.connect", connect) { DiscordPresence.authorize() })
            }
            error?.let { add(Ps2Node.Line("friends.error", it, Ps2LineStyle.DIM)) }
            if (status == DiscordPresence.CONNECTED) {
                add(Ps2Node.Setting("friends.notify", notify, Ps2Editor.Toggle({ DiscordPresence.notifyState.value }) { DiscordPresence.notifyInGame = it }, { if (DiscordPresence.notifyState.value) on else off }, description = notifyDesc))
                add(Ps2Node.Setting("friends.showGame", showGame, Ps2Editor.Toggle({ DiscordPresence.showGameState.value }) { DiscordPresence.showGameName = it }, { if (DiscordPresence.showGameState.value) on else off }, description = showGameDesc))
                if (friends.isEmpty()) add(Ps2Node.Line("friends.nobody", "$playingNow: $nobody", Ps2LineStyle.DIM))
                else add(Ps2Node.Folder("friends.playing", "$playingNow (${friends.size})", layout = Ps2Layout.GRID, live = true) { DiscordPresence.friends.value.map { friendPage(it) } })
            }
        }
    }
}

/**
 * Remote Play's joining side as PS2 Mode lists: a code from a friend (typed or pasted), the hosts
 * found on this Wi-Fi (looked for when asked, for a minute), an address typed in, and how the
 * stream screen behaves. Hosting is offered over a game, from the in-game menu, as in the regular
 * UI. Joining opens the stream itself, the same viewer as everywhere.
 */
@Composable
internal fun ps2RemotePlayNode(controller: Ps2Controller): Ps2Node.Folder {
    val context = LocalContext.current
    var hosts by remember { mutableStateOf(emptyList<RemotePlayHostInfo>()) }
    var scanning by remember { mutableStateOf(false) }
    var refused by remember { mutableStateOf(false) }
    val localNetwork = com.armsx2.remoteplay.rememberLocalNetworkAccess()
    DisposableEffect(scanning) {
        if (!scanning) return@DisposableEffect onDispose {}
        val browser = HostBrowser(context) { hosts = it }
        browser.start()
        onDispose { browser.stop() }
    }
    LaunchedEffect(scanning) {
        if (scanning) {
            delay(60_000)
            scanning = false
        }
    }
    val title = str("remoteplay.title")
    val explain = str("remoteplay.explain")
    val codeTitle = str("remoteplay.join.code")
    val codeHint = str("remoteplay.join.codeHint")
    val codeField = str("remoteplay.join.codeField")
    val badCode = str("remoteplay.join.badCode")
    val paste = str("remoteplay.code.paste")
    val joinTitle = str("remoteplay.join.title")
    val refusedText = str("remoteplay.permission.join")
    val searching = str("remoteplay.join.searching")
    val howToHost = str("remoteplay.join.howToHost")
    val scan = str("remoteplay.join.scan")
    val scanStop = str("remoteplay.join.scanStop")
    val scanHint = str("remoteplay.join.scanHint")
    val connect = str("remoteplay.join.connect")
    val manual = str("remoteplay.join.manual")
    val addressHint = str("remoteplay.join.address")
    val screenTitle = str("remoteplay.screen.title")
    val screenNote = str("remoteplay.screen.note")
    val modes = listOf(str("remoteplay.screen.tap"), str("remoteplay.screen.on"), str("remoteplay.screen.off"))
    val exitLabel = str("remoteplay.screen.exit")
    val exitDesc = str("remoteplay.screen.exitDesc")
    val touchLabel = str("remoteplay.screen.touch")
    val touchDesc = str("remoteplay.screen.touchDesc")
    val statsLabel = str("remoteplay.screen.stats")
    val statsDesc = str("remoteplay.screen.statsDesc")
    val qosLabel = str("remoteplay.screen.qos")
    val qosDesc = str("remoteplay.screen.qosDesc")
    val (on, off) = ps2OnOff()

    // A six-character lobby code, or a whole pasted invite; online works without the local network.
    fun join(code: String) {
        val lobby = RemotePlayLobby.normalize(code)
        val offer = if (lobby == null) RemotePlayProtocol.decodeCode(code) else null
        when {
            lobby != null -> localNetwork { RemotePlayViewerActivity.startWithLobby(context, lobby) }
            offer != null && offer.optString("t") == "offer" -> localNetwork { RemotePlayViewerActivity.startWithInvite(context, offer) }
            else -> controller.tell(badCode)
        }
    }

    fun joinAddress(text: String) {
        val value = text.trim()
        if (value.isEmpty()) return
        val colon = value.lastIndexOf(':')
        val port = if (colon > 0) value.substring(colon + 1).toIntOrNull()?.takeIf { it in 1..65535 } else null
        val host = if (port != null) value.substring(0, colon) else value
        localNetwork { allowed ->
            if (!allowed) refused = true
            RemotePlayViewerActivity.start(context, host, port ?: RemotePlayProtocol.PORT, host)
        }
    }

    return Ps2Node.Folder("remoteplay", title, layout = Ps2Layout.ROWS, live = true, onClose = { scanning = false }) {
        buildList {
            add(Ps2Node.Line("rp.explain", explain, Ps2LineStyle.DIM))
            add(
                Ps2Node.Folder("rp.code", codeTitle, layout = Ps2Layout.ROWS) {
                    listOf(
                        Ps2Node.Line("rp.codeHint", codeHint, Ps2LineStyle.DIM),
                        Ps2Node.Action("rp.type", codeField) { controller.type(codeField) { typed -> if (typed.isNotBlank()) join(typed.trim()) } },
                        Ps2Node.Action("rp.paste", paste) {
                            val pasted = com.armsx2.remoteplay.clipboardText(context)?.trim().orEmpty()
                            if (pasted.isEmpty()) controller.tell(badCode) else join(pasted)
                        },
                    )
                },
            )
            add(
                Ps2Node.Folder("rp.wifi", joinTitle, layout = Ps2Layout.ROWS, live = true) {
                    buildList {
                        if (refused) add(Ps2Node.Line("rp.refused", refusedText, Ps2LineStyle.DIM))
                        if (scanning) {
                            add(Ps2Node.Action("rp.scanStop", scanStop) { scanning = false })
                            if (hosts.isEmpty()) {
                                add(Ps2Node.Line("rp.searching", searching, Ps2LineStyle.BODY))
                                add(Ps2Node.Line("rp.howToHost", howToHost, Ps2LineStyle.DIM))
                            }
                        } else {
                            add(Ps2Node.Action("rp.scan", scan) {
                                localNetwork { allowed ->
                                    refused = !allowed
                                    scanning = allowed
                                }
                            })
                            add(Ps2Node.Line("rp.scanHint", scanHint, Ps2LineStyle.DIM))
                        }
                        hosts.forEach { host ->
                            add(Ps2Node.Action("rp.host:${host.address}:${host.port}", host.name, sub = host.game.ifBlank { null }) {
                                localNetwork { allowed ->
                                    if (allowed) RemotePlayViewerActivity.start(context, host.address, host.port, host.name) else refused = true
                                }
                            })
                        }
                    }
                },
            )
            add(
                Ps2Node.Folder("rp.manual", manual, layout = Ps2Layout.ROWS) {
                    listOf(Ps2Node.Action("rp.address", addressHint) { controller.type(addressHint) { joinAddress(it) } })
                },
            )
            add(
                Ps2Node.Folder("rp.screen", screenTitle, layout = Ps2Layout.ROWS, live = true) {
                    val entries = RevealMode.entries
                    listOf(
                        Ps2Node.Line("rp.screenNote", screenNote, Ps2LineStyle.DIM),
                        Ps2Node.Setting(
                            "rp.exit", exitLabel,
                            Ps2Editor.Choice(modes, { entries.indexOf(RemotePlayPrefs.exitButton(context)) }) { RemotePlayPrefs.setExitButton(context, entries[it]) },
                            { modes[entries.indexOf(RemotePlayPrefs.exitButton(context)).coerceAtLeast(0)] },
                            description = exitDesc,
                        ),
                        Ps2Node.Setting(
                            "rp.touch", touchLabel,
                            Ps2Editor.Choice(modes, { entries.indexOf(RemotePlayPrefs.touchControls(context)) }) { RemotePlayPrefs.setTouchControls(context, entries[it]) },
                            { modes[entries.indexOf(RemotePlayPrefs.touchControls(context)).coerceAtLeast(0)] },
                            description = touchDesc,
                        ),
                        Ps2Node.Setting("rp.stats", statsLabel, Ps2Editor.Toggle({ RemotePlayPrefs.streamStats(context) }) { RemotePlayPrefs.setStreamStats(context, it) }, { if (RemotePlayPrefs.streamStats(context)) on else off }, description = statsDesc),
                        Ps2Node.Setting("rp.qos", qosLabel, Ps2Editor.Toggle({ RemotePlayPrefs.wifiQos(context) }) { RemotePlayPrefs.setWifiQos(context, it) }, { if (RemotePlayPrefs.wifiQos(context)) on else off }, description = qosDesc),
                    )
                },
            )
        }
    }
}
