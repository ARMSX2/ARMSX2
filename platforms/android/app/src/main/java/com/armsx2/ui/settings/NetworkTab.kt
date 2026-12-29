package com.armsx2.ui.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.config.NetworkSettings
import com.armsx2.config.Settings
import com.armsx2.ui.common.ConfirmOverlay
import com.armsx2.ui.common.NotifyOverlay
import com.armsx2.config.Dev9HostMapping
import com.armsx2.i18n.str
import com.armsx2.ui.Colors
import com.armsx2.ui.InGameOverlay
import java.net.NetworkInterface

@Composable
internal fun NetworkPlaySection(state: MutableState<Settings>) {
    val saved = state.value.network
    val scope = InGameOverlay.settingsScope.value
    val serial = InGameOverlay.currentSerial.value
    var draft by remember(saved, scope, serial) { mutableStateOf(saved) }
    var confirming by remember(saved, scope, serial) { mutableStateOf(false) }
    val context = androidx.compose.ui.platform.LocalContext.current
    val derivedPeerId = remember { derivePeerId(context) }
    val localAddresses = enumerateLocalIPv4()
    val netMode = if (draft.dev9EthApi != "Local Link") 0 else if (draft.localLinkHost) 1 else 2
    val mode = if (draft.dev9EthEnable) netMode + 1 else 0
    val supported = saved.dev9EthApi in listOf("Sockets", "Local Link")
    val valid = mode < 2 || (
        draft.localLinkPort in 1024..65535 &&
        draft.localLinkRoomCode.matches(Regex("[A-Za-z0-9]{4,12}")) &&
        (mode != 3 || (validHostname(draft.localLinkAddress) && draft.localLinkAddress != "0.0.0.0"))
    )

    fun stage(updated: NetworkSettings) { draft = updated }

    Column(Modifier.fillMaxWidth()) {
        HelpText(str("network.enableDev9Ethernet.desc"))
        if (draft.dev9EthEnable && !supported && draft.dev9EthApi == saved.dev9EthApi)
            HelpText(str("network.unsupportedAdapter"))
        SegmentedRow(
            label = str("network.ps2Mode"),
            options = listOf(str("common.off"), str("network.mode.online"),
                str("network.mode.host"), str("network.mode.join")),
            selectedIndex = if (draft.dev9EthEnable && draft.dev9EthApi !in listOf("Sockets", "Local Link")) -1 else mode,
            description = str("network.mode.description"),
            field = "dev9EthEnable",
        ) { selected ->
            stage(when (selected) {
                0 -> saved.copy(dev9EthEnable = false)
                1 -> saved.copy(dev9EthEnable = true, dev9EthApi = "Sockets")
                2 -> draft.copy(dev9EthEnable = true, dev9EthApi = "Local Link",
                    localLinkHost = true, localLinkPeerId = 1,
                    localLinkRoomCode = draft.localLinkRoomCode.takeIf {
                        it.matches(Regex("[A-Za-z0-9]{4,12}"))
                    } ?: generateRoomCode())
                else -> draft.copy(dev9EthEnable = true, dev9EthApi = "Local Link",
                    localLinkHost = false, localLinkPeerId = derivedPeerId,
                    localLinkRoomCode = draft.localLinkRoomCode)
            })
        }
        SettingsDivider()
        if (mode >= 2) {
            HelpText(str("network.localLink.help"))
            // First row in the section, because "which of my games can even do this?" is the first
            // question and the honest answer is a list we should not try to maintain ourselves.
            ActionRow(
                controllerId = "network.localLink.gamesList",
                label = str("network.localLink.gamesList"),
                description = str("network.localLink.gamesList.desc"),
                context = context,
            ) {
                android.content.Intent(
                    android.content.Intent.ACTION_VIEW,
                    android.net.Uri.parse(LAN_GAMES_URL),
                )
            }
            SettingsDivider()
            ActionRow(
                controllerId = "network.localLink.wifi",
                label = str("network.localLink.wifiSettings"),
                description = str("network.localLink.wifiSettings.desc"),
                context = context,
            ) {
                android.content.Intent(android.provider.Settings.ACTION_WIFI_SETTINGS)
            }
            SettingsDivider()
            if (netMode == 1) {
                ReadOnlyRow(
                    label = str("network.localLink.hostAddress"),
                    value = localAddresses.joinToString(", ").ifEmpty { str("network.localLink.noAddress") },
                    description = str("network.localLink.hostAddress.desc"),
                )
            } else {
                LocalLinkRow(
                    controllerId = "network.localLink.address",
                    label = str("network.localLink.address"),
                    value = draft.localLinkAddress,
                    description = str("network.localLink.address.desc"),
                    fieldLabel = str("network.address"),
                ) { stage(draft.copy(localLinkAddress = it)) }
            }
            SettingsDivider()
            LocalLinkRow(
                controllerId = "network.localLink.port",
                label = str("network.localLink.port"),
                value = draft.localLinkPort.toString(),
                description = str("network.localLink.port.desc"),
                fieldLabel = str("network.localLink.port"),
            ) { stage(draft.copy(localLinkPort = it.toIntOrNull() ?: 0)) }
            SettingsDivider()
            LocalLinkRow(
                controllerId = "network.localLink.roomCode",
                label = str("network.localLink.roomCode"),
                value = draft.localLinkRoomCode,
                description = str("network.localLink.roomCode.desc"),
                fieldLabel = str("network.localLink.roomCode"),
                onGenerate = if (netMode == 1) ({ stage(draft.copy(localLinkRoomCode = generateRoomCode())) }) else null,
            ) {
                // Uppercased to match the native side, which normalises before deriving the key.
                // An out-of-range code disables DEV9 entirely; validate the draft before saving.
                val cleaned = it.uppercase().filter { c -> c in 'A'..'Z' || c in '0'..'9' }.take(12)
                stage(draft.copy(localLinkRoomCode = cleaned))
            }
            // Loud, visible warning instead of the silent "no network adapter" the game reports.
            if (draft.localLinkRoomCode.length !in 4..12)
                HelpText(str("network.localLink.roomCode.invalid"))
            SettingsDivider()
            ReadOnlyRow(
                label = str("network.localLink.peerId"),
                value = (if (netMode == 1) 1 else draft.localLinkPeerId).toString(),
                description = str("network.localLink.peerId.desc"),
            )
            HelpText(str("network.localLink.limits"))
            Spacer(Modifier.height(8.dp))
        }
        if (draft != saved) {
            if (!valid) HelpText(str("network.setup.invalid"))
            HelpText(str("network.setup.pending"))
            if (valid)
                NetworkAction("network.applyMode", str("action.apply")) { confirming = true }
            NetworkAction("network.cancelMode", str("action.cancel")) { draft = saved }
        }
    }
    if (confirming) {
        ConfirmOverlay(
            title = str("network.reconnect.title"),
            message = str("network.reconnect.message"),
            onConfirm = {
                confirming = false
                if (InGameOverlay.settingsScope.value == scope &&
                    InGameOverlay.currentSerial.value == serial && state.value.network == saved)
                    InGameOverlay.saveSettings(state.value.copy(network = draft))
            },
            onDismiss = { confirming = false },
            idPrefix = "network-mode",
        )
    }
}

private fun validIPv4(value: String): Boolean {
    val parts = value.split('.')
    return parts.size == 4 && parts.all { part ->
        part.isNotEmpty() && part.all { it in '0'..'9' } &&
            (part.toIntOrNull() ?: -1) in 0..255 && (part == "0" || !part.startsWith('0'))
    }
}

private fun validHostname(value: String): Boolean =
    value.length in 1..253 && value.removeSuffix(".").split('.').all {
        it.length in 1..63 && it.matches(Regex("[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?"))
    } && (!value.all { it in '0'..'9' || it == '.' } || validIPv4(value))

@Composable
private fun NetworkAction(id: String, label: String, action: () -> Unit) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action(id, label) { action() })
        return
    }
    TextButton(onClick = action, modifier = Modifier.controllerFocusable(id, onConfirm = action)) {
        Text(label)
    }
}

@Composable
fun NetworkTab(state: MutableState<Settings>) {
    val s = state.value
    val scope = InGameOverlay.settingsScope.value
    val serial = InGameOverlay.currentSerial.value
    val scroll = settingsScrollState()
    ControllerAutoScroll(scroll)
    val adapters = enumerateAdapters()
    var pending by remember(s.network, scope, serial) { mutableStateOf<NetworkSettings?>(null) }
    var invalid by remember(s.network, scope, serial) { mutableStateOf(false) }
    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)
    fun stage(updated: NetworkSettings) {
        if (updated != s.network) pending = updated
    }
    val primaryModes = listOf("Internal", "Manual", "Auto")
    val secondaryModes = listOf("None", "Internal", "Manual", "Auto")
    val addressLabel = str("network.address")
    Column(Modifier.fillMaxWidth()) {
        // The pause menu has it under Features, where it needs a running game.
        NetworkPlaySection(state)
        SettingsDivider()
        if (!s.network.dev9EthEnable || s.network.dev9EthApi != "Local Link") {
            val selected = s.network.dev9EthDevice.ifEmpty { "Auto" }
            if (selected !in adapters) HelpText(str("network.interface.unavailable"))
            DeviceChooser(selected, (adapters + selected).distinct()) {
                if (it in adapters) stage(s.network.copy(dev9EthDevice = it))
            }
            SettingsDivider()
        }
        SegmentedRow(
            label = str("network.primaryDns"),
            options = listOf(str("network.dns.internal"), str("network.dns.manual"), str("network.dns.auto")),
            selectedIndex = primaryModes.indexOf(s.network.dev9ModeDns1),
            description = str("network.dns.primary.help").takeUnless { com.armsx2.BuildConfig.LINUX }, // Advice for Android.
            field = "dev9ModeDns1",
        ) {
            if (primaryModes[it] == "Manual" &&
                (!validIPv4(s.network.dev9Dns1) || s.network.dev9Dns1 == "0.0.0.0")) {
                com.armsx2.ui.home.LibraryKeyboard.open(s.network.dev9Dns1, placeholder = addressLabel, punctuation = true, onDone = { typed ->
                    val value = typed.trim()
                    if (validIPv4(value) && value != "0.0.0.0")
                        stage(s.network.copy(dev9ModeDns1 = "Manual", dev9Dns1 = value))
                    else invalid = true
                })
            } else stage(s.network.copy(dev9ModeDns1 = primaryModes[it]))
        }
        if (s.network.dev9ModeDns1 == "Manual") {
            EditableTextRow(str("network.dns1"), s.network.dev9Dns1) {
                if (validIPv4(it) && it != "0.0.0.0") stage(s.network.copy(dev9Dns1 = it))
                else invalid = true
            }
        }
        SettingsDivider()
        SegmentedRow(
            label = str("network.secondaryDns"),
            options = listOf(str("network.dns.none"), str("network.dns.internal"),
                str("network.dns.manual"), str("network.dns.auto")),
            selectedIndex = secondaryModes.indexOf(s.network.dev9ModeDns2).coerceAtLeast(0),
            description = str("network.dns.secondary.help"),
            field = "dev9ModeDns2",
        ) { index ->
            val mode = secondaryModes[index]
            if (mode == "Manual" && (!validIPv4(s.network.dev9Dns2) || s.network.dev9Dns2 == "0.0.0.0")) {
                com.armsx2.ui.home.LibraryKeyboard.open(s.network.dev9Dns2, placeholder = addressLabel, punctuation = true, onDone = { typed ->
                    val address = typed.trim()
                    if (validIPv4(address) && address != "0.0.0.0")
                        stage(s.network.copy(dev9ModeDns2 = mode, dev9Dns2 = address))
                    else invalid = true
                })
            } else stage(s.network.copy(dev9ModeDns2 = mode))
        }
        if (s.network.dev9ModeDns2 == "Manual") {
            EditableTextRow(str("network.dns2"), s.network.dev9Dns2) {
                if (validIPv4(it) && it != "0.0.0.0") stage(s.network.copy(dev9Dns2 = it))
                else invalid = true
            }
        }
        SettingsDivider()
        // The entries are answered only by the internal DNS server, which the PS2 is pointed at only
        // when DNS 1 or DNS 2 is Internal. Say so beside them rather than let them sit unused.
        if (s.network.dev9EthHosts.any { it.enabled } &&
            s.network.dev9ModeDns1 != "Internal" && s.network.dev9ModeDns2 != "Internal")
            HelpText(str("network.hostMappings.needsInternal"), Modifier.padding(top = 2.dp))
        run {
            val hosts = s.network.dev9EthHosts
            fun save(list: List<Dev9HostMapping>) = stage(s.network.copy(dev9EthHosts = list))
            fun edit(i: Int, change: (Dev9HostMapping) -> Dev9HostMapping) =
                save(hosts.toMutableList().also { it[i] = change(it[i]) })
            hosts.forEachIndexed { i, entry ->
                Text(
                    "${str("network.host")} ${i + 1}" + if (entry.name.isNotBlank()) ": ${entry.name}" else "",
                    color = Colors.pasx2_blue,
                    fontWeight = FontWeight.Bold,
                    fontSize = 14.sp,
                    modifier = Modifier.padding(top = 8.dp, bottom = 2.dp),
                )
                EditableTextRow(str("network.host.name"), entry.name, emptyText = str("network.host.noName"), focusId = "host$i.name") { v ->
                    edit(i) { it.copy(name = v) }
                }
                // Clearing the hostname removes the entry, as Remove does: an entry with no hostname
                // matches nothing and is dropped when settings are read back anyway.
                EditableTextRow(str("network.host.hostname"), entry.url, emptyText = "", focusId = "host$i.url") { v ->
                    if (validHostname(v)) edit(i) { it.copy(url = v) } else invalid = true
                }
                EditableTextRow(str("network.host.ip"), entry.ip, focusId = "host$i.ip") { v ->
                    if (validIPv4(v) && v != "0.0.0.0") edit(i) { it.copy(ip = v) } else invalid = true
                }
                ToggleRow(str("network.host.enabled"), entry.enabled, focusId = "host$i.enabled") { on ->
                    if (!on || (validHostname(entry.url) && validIPv4(entry.ip) && entry.ip != "0.0.0.0"))
                        edit(i) { it.copy(enabled = on) }
                    else invalid = true
                }
                HostRemoveRow(str("network.host.remove"), focusId = "host$i.remove") {
                    save(hosts.filterIndexed { j, _ -> j != i })
                }
                SettingsDivider()
            }
            // A new entry starts from its hostname; its name and address are then set on its own rows.
            EditableTextRow(str("network.addHost"), "", emptyText = "", focusId = "host.add") { newUrl ->
                if (validHostname(newUrl))
                    save(hosts + Dev9HostMapping(url = newUrl, ip = "0.0.0.0", enabled = false))
                else invalid = true
            }
            SettingsDivider()
        }
        ToggleRow(str("network.logDhcp"), s.network.dev9EthLogDhcp, field = "dev9EthLogDhcp") {
            apply(s.copy(network = s.network.copy(dev9EthLogDhcp = it)))
        }
        SettingsDivider()
        ToggleRow(str("network.logDns"), s.network.dev9EthLogDns, field = "dev9EthLogDns") {
            apply(s.copy(network = s.network.copy(dev9EthLogDns = it)))
        }
        SettingsDivider()

    }
    pending?.let { updated ->
        ConfirmOverlay(
            title = str("network.reconnect.title"),
            message = str("network.reconnect.message"),
            onConfirm = {
                pending = null
                if (InGameOverlay.settingsScope.value == scope &&
                    InGameOverlay.currentSerial.value == serial && state.value.network == s.network)
                    apply(state.value.copy(network = updated))
            },
            onDismiss = { pending = null },
            idPrefix = "network-diagnostics",
        )
    }
    if (invalid) NotifyOverlay(
        title = str("network.invalid.title"),
        message = str("network.invalid.address"),
        onDismiss = { invalid = false },
        idPrefix = "network-validation",
    )

}

@Composable
internal fun VirtualHddSection(state: MutableState<Settings>) {
    val s = state.value
    fun apply(updated: Settings) {
        if (com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED)
            InGameOverlay.saveSettings(updated)
    }
    if (com.armsx2.runtime.MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED) {
        HelpText(str("network.hdd.stopped"))
        return
    }
    Column(Modifier.fillMaxWidth()) {
        ToggleRow(str("network.enableDev9VirtualHdd"), s.network.dev9HddEnable, field = "dev9HddEnable") {
            apply(s.copy(network = s.network.copy(dev9HddEnable = it, dev9HddFile = s.network.dev9HddFile.ifEmpty { "DEV9hdd.raw" })))
        }
        SettingsDivider()
        HddFileRow(
            fileName = s.network.dev9HddFile.ifEmpty { "DEV9hdd.raw" },
            onChange = { apply(s.copy(network = s.network.copy(dev9HddFile = it.ifEmpty { "DEV9hdd.raw" }))) },
            onReset = { apply(s.copy(network = s.network.copy(dev9HddFile = "DEV9hdd.raw"))) },
        )
        HelpText(str("network.hddImage.help"))
    }
}



/** This device's own LAN IPv4 addresses, so a host can read one out to the guests instead of being
 *  told to go hunting in Android's settings. Hotspot interfaces are included on purpose — a hotspot
 *  is the most reliable way to get two handhelds onto one network. */
private fun enumerateLocalIPv4(): List<String> {
    val out = linkedSetOf<String>()
    runCatching {
        val interfaces = NetworkInterface.getNetworkInterfaces() ?: return@runCatching
        for (iface in interfaces.toList()) {
            val usable = runCatching { iface.isUp && !iface.isLoopback }.getOrDefault(false)
            if (!usable) continue
            for (addr in iface.inetAddresses.toList()) {
                if (addr is java.net.Inet4Address && !addr.isLoopbackAddress)
                    addr.hostAddress?.let { out.add(it) }
            }
        }
    }
    return out.toList()
}

/** A fresh 8-character room code. Seeded automatically when LAN mode is first selected, because an
 *  empty code silently disables DEV9 (see the Network mode onChange for the full failure chain).
 *  Uppercase alphanumerics only, matching what the native side normalises to. */
private fun generateRoomCode(): String {
    val alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789" // no I/O/0/1 — these get read aloud
    return (1..8).map { alphabet[kotlin.random.Random.nextInt(alphabet.length)] }.joinToString("")
}

/** A stable guest peer id in 2..65533, derived from ANDROID_ID so it differs per device and never
 *  needs to be chosen by hand. 1 is reserved for the host by the wire protocol. */
private fun derivePeerId(context: android.content.Context): Int {
    val seed = runCatching {
        android.provider.Settings.Secure.getString(
            context.contentResolver,
            android.provider.Settings.Secure.ANDROID_ID,
        )
    }.getOrNull().orEmpty().ifEmpty { android.os.Build.FINGERPRINT }
    // 65532 slots starting at 2; abs() on the hash, guarding Int.MIN_VALUE.
    val h = seed.hashCode()
    val positive = if (h == Int.MIN_VALUE) 0 else if (h < 0) -h else h
    return 2 + (positive % 65532)
}

/** A tappable label+subtitle row that fires an Intent. Used for the Wi-Fi shortcut (the devices have
 *  to be on one network before any of this works, and that is the step people miss) and for the
 *  supported-games list. Registers with the pad-nav registry — without that the whole Local Link
 *  section was unreachable on a controller, since only the shared ToggleRow/SegmentedRow widgets
 *  self-register and every custom row here was skipped. */
@Composable
private fun ActionRow(
    controllerId: String,
    label: String,
    description: String,
    context: android.content.Context,
    intent: () -> android.content.Intent,
) {
    val fire = {
        // runCatching: no ACTION_VIEW handler (no browser) or a blocked settings intent must not
        // take the settings screen down with it.
        runCatching {
            context.startActivity(intent().addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK))
        }
        Unit
    }
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action(controllerId, label, description = description) { fire() })
        return
    }
    Row(
        Modifier
            .fillMaxWidth()
            .height(64.dp)
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = fire)
            .controllerFocusable(controllerId, onConfirm = fire)
            .padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column {
            Text(
                label,
                color = MaterialTheme.colorScheme.onSurface,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                description,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                fontSize = 12.sp,
            )
        }
    }
}

/** Wikipedia's LAN-games section: the authoritative answer to "which games can I actually use this
 *  with?", which is the first thing anyone asks. Kept as a link rather than a baked-in list so it
 *  can't go stale in our strings. */
private const val LAN_GAMES_URL =
    "https://en.wikipedia.org/wiki/List_of_PlayStation_2_online_games#LAN_Games"

/** A non-editable value row (host address, local peer id) — same shape as the editable rows so the
 *  section reads consistently, but with no tap target, because these are computed, not chosen. */
@Composable
private fun ReadOnlyRow(label: String, value: String, description: String) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("network.ro:$label", label, sub = value, description = description) {})
        return
    }
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .padding(horizontal = 6.dp, vertical = 8.dp),
    ) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(
                label,
                color = MaterialTheme.colorScheme.onSurface,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.weight(1f))
            Text(
                value,
                color = Color(0xFFCCCCCC),
                fontSize = 14.sp,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
        }
        Text(
            description,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontSize = 12.sp,
            modifier = Modifier.padding(top = 3.dp),
        )
    }
}

/**
 * A Local Link field: same look as [EditableTextRow], but it shows a description under the label
 * and does not assume the value is an IP address. [EditableTextRow] prefills AND displays
 * "0.0.0.0" for an empty value and hardcodes the edit dialog's field label to "Address" — correct
 * for the DNS/gateway rows it serves, wrong for a room code, a port or a peer id. Kept separate
 * rather than adding switches to that one, which has a dozen existing call sites.
 *
 * onChange receives the trimmed text once, on Done; callers do their own validation/coercion.
 */
@Composable
private fun LocalLinkRow(
    controllerId: String,
    label: String,
    value: String,
    description: String,
    fieldLabel: String,
    /** When supplied, adds a Generate action (button + D-pad Right) that fills the field. Used for
     *  the room code, which has validity rules a person shouldn't have to remember. */
    onGenerate: (() -> Unit)? = null,
    onChange: (String) -> Unit,
) {
    // Text entry goes through LibraryKeyboard, NOT an AlertDialog. A Compose dialog takes its own
    // focused window and swallows gamepad keys, so a pad user could open it and then be stuck with
    // no way to type or dismiss. LibraryKeyboard is D-pad navigable by design, and it also honours
    // the "Use system keyboard" preference for touch users.
    val edit = {
        com.armsx2.ui.home.LibraryKeyboard.open(value, placeholder = fieldLabel, punctuation = true, onDone = { onChange(it.trim()) })
    }
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val notSet = str("network.localLink.notSet")
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                controllerId, label,
                com.armsx2.ui.ps2.Ps2Editor.Text({ value }, onChange),
                { value.ifEmpty { notSet } },
                description = description,
                options = if (onGenerate != null) listOf(com.armsx2.ui.ps2.Ps2Option(str("network.localLink.generate")) { onGenerate() }) else emptyList(),
            ),
        )
        return
    }
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = edit)
            .controllerFocusable(
                controllerId,
                onConfirm = edit,
                // D-pad Right regenerates, matching how other rows use left/right to adjust.
                onRight = onGenerate,
            )
            .padding(horizontal = 6.dp, vertical = 8.dp),
    ) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(
                label,
                color = MaterialTheme.colorScheme.onSurface,
                fontSize = 16.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Spacer(Modifier.weight(1f))
            Text(
                value.ifEmpty { str("network.localLink.notSet") },
                color = Color(0xFFCCCCCC),
                fontSize = 14.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (onGenerate != null) {
                // One-tap valid code, without opening the editor. Its own clickable consumes the
                // tap, so it does not also open the row's edit dialog.
                TextButton(onClick = onGenerate) { Text(str("network.localLink.generate")) }
            }
        }
        Text(
            description,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontSize = 12.sp,
            modifier = Modifier.padding(top = 3.dp),
        )
    }
}

/** [emptyText] is shown when [value] is empty; the address rows show 0.0.0.0, the host entries' name
 *  and hostname rows something else. [focusId] must be unique on the screen: the host entries repeat
 *  their labels, so they pass their own. */
@Composable
private fun EditableTextRow(
    label: String,
    value: String,
    emptyText: String = "0.0.0.0",
    focusId: String = label,
    onChange: (String) -> Unit,
) {
    // No modal at all. Text entry goes through LibraryKeyboard, exactly like LocalLinkRow above
    // — and these rows needed the change twice over: the dialog swallowed the pad, AND the row
    // carried no registry registration, so it could not be reached to open it in the first place.
    val fieldLabel = if (emptyText == "0.0.0.0") str("network.address") else label
    val edit = {
        com.armsx2.ui.home.LibraryKeyboard.open(
            value.ifEmpty { if (emptyText == "0.0.0.0") "0.0.0.0" else "" },
            placeholder = fieldLabel,
            punctuation = true,
            onDone = { onChange(it.trim()) },
        )
    }
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("network.field:$focusId", label, sub = value.ifEmpty { emptyText }) { edit() })
        return
    }
    Row(
        Modifier
            .fillMaxWidth()
            .height(64.dp)
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = edit)
            .controllerFocusable("network.field:$focusId", onConfirm = edit)
            .padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, color = MaterialTheme.colorScheme.onSurface, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        Spacer(Modifier.weight(1f))
        Text(
            value.ifEmpty { emptyText },
            color = Color(0xFFCCCCCC),
            fontSize = 14.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

/** Removes a DNS host entry. Same shape as the rows around it, in the error colour. */
@Composable
private fun HostRemoveRow(label: String, focusId: String, onRemove: () -> Unit) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("network.field:$focusId", label) { onRemove() })
        return
    }
    Row(
        Modifier
            .fillMaxWidth()
            .height(56.dp)
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = onRemove)
            .controllerFocusable("network.field:$focusId", onConfirm = onRemove)
            .padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, color = MaterialTheme.colorScheme.error, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun DeviceChooser(
    selected: String,
    adapters: List<String>,
    onChange: (String) -> Unit,
) {
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Setting(
                "network.device", str("network.ethernetDevice"),
                com.armsx2.ui.ps2.Ps2Editor.Choice(adapters, { adapters.indexOf(selected).coerceAtLeast(0) }) { i -> adapters.getOrNull(i)?.let(onChange) },
                { selected },
            ),
        )
        return
    }
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .padding(horizontal = 6.dp, vertical = 4.dp),
    ) {
        Text(str("network.ethernetDevice"), color = MaterialTheme.colorScheme.onSurface, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        Spacer(Modifier.height(4.dp))
        adapters.forEach { adapter ->
            val active = adapter == selected
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .height(56.dp)
                    .clickable { onChange(adapter) }
                    .controllerFocusable("network.device:$adapter", onConfirm = { onChange(adapter) })
                    .padding(horizontal = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    adapter,
                    color = if (active) Colors.pasx2_blue else Color(0xFFCCCCCC),
                    fontSize = 15.sp,
                    fontWeight = if (active) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(Modifier.weight(1f))
                if (active) {
                    Text(str("network.selected"), color = Colors.pasx2_blue, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                }
            }
        }
    }
}

@Composable
private fun HddFileRow(fileName: String, onChange: (String) -> Unit, onReset: () -> Unit) {
    // Same treatment as EditableTextRow: the keyboard, not a dialog. D-pad Left resets, matching
    // how every other row in this app uses left/right on the focused control.
    val fieldLabel = str("network.hddImage.fieldLabel")
    val edit = {
        com.armsx2.ui.home.LibraryKeyboard.open(fileName, placeholder = fieldLabel, onDone = { onChange(it.trim()) })
    }
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Action(
                "network.hddImage", str("network.hddImage.title"), sub = fileName,
                options = listOf(com.armsx2.ui.ps2.Ps2Option(str("action.reset")) { onReset() }),
            ) { edit() },
        )
        return
    }
    Box(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(rowAura())
            .clickable(onClick = edit)
            .controllerFocusable("network.hddImage", onConfirm = edit, onLeft = onReset)
            .padding(horizontal = 6.dp, vertical = 4.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Column(modifier = Modifier.weight(1f)) {
                Text(str("network.hddImage.title"), color = MaterialTheme.colorScheme.onSurface, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                Text(fileName, color = MaterialTheme.colorScheme.onSurfaceVariant, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Text(
                str("action.reset"),
                color = Colors.pasx2_blue,
                fontSize = 15.sp,
                fontWeight = FontWeight.Bold,
                modifier = Modifier.clickable { onReset() }.padding(start = 8.dp),
            )
        }
    }
}

private fun enumerateAdapters(): List<String> {
    val out = linkedSetOf("Auto")
    runCatching {
        val interfaces = NetworkInterface.getNetworkInterfaces() ?: return@runCatching
        interfaces.toList()
            .filter { iface ->
                runCatching {
                    iface.isUp && !iface.isLoopback && !iface.isVirtual
                }.getOrDefault(false)
            }
            .mapTo(out) { it.name }
    }
    return out.toList()
}
