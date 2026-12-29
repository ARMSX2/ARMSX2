// NetworkSettingsView.swift — PS2 HDD, ethernet adapter and DNS hosts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
#if canImport(UIKit)
import UIKit
#endif

struct NetworkSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var hosts: [DEV9Host] = []
    @State private var lastPersistedHosts: [DEV9Host] = []
    @State private var networkAdapters: [String] = []
    @State private var hasLoadedHosts = false
    @State private var hostSaveTask: Task<Void, Never>?

    static let controllerTargetOrder = [
        "settings.network.hdd-enabled",
        "settings.network.default-hdd",
        "settings.network.ethernet-enabled",
        "settings.network.adapter",
        "settings.network.log-dhcp",
        "settings.network.log-dns",
        "settings.network.dns1",
        "settings.network.dns2",
        "settings.network.add-host",
    ]

    var body: some View {
        SettingsForm(order: Self.controllerTargetOrder) {
            SettingsGroup("PS2 HDD", note: "Restart the game to apply.") {
                SettingsToggle("Enable DEV9 Virtual HDD", id: "settings.network.hdd-enabled",
                               isOn: Bindable(settings.network).dev9HddEnabled,
                               line: "For games that want a PS2 hard drive.",
                               info: "If a compatible HDD image is present in app storage, games that expect an internal hard drive can use it. The image is kept out of iCloud backups.",
                               default: false)

                HStack {
                    Text(settings.localized("Image"))
                    Spacer()
                    Text(settings.network.dev9HddFile.isEmpty ? "DEV9hdd.raw" : settings.network.dev9HddFile)
                        .foregroundStyle(.secondary)
                        .font(.caption)
                }
#if ARMSX2_PS2_MODE
                .ps2Line(settings.localized("Image"),
                         settings.network.dev9HddFile.isEmpty ? "DEV9hdd.raw" : settings.network.dev9HddFile)
#endif

                SettingsButton("Use Default HDD Image", id: "settings.network.default-hdd", icon: "internaldrive") {
                    settings.network.dev9HddFile = "DEV9hdd.raw"
                }
            }

            // The rows below stay enabled while Ethernet is off: disabling them made the focus
            // graph end at Enable DEV9 Ethernet.
            SettingsGroup("Online / Ethernet", note: "Restart the game to apply.") {
                SettingsToggle("Enable DEV9 Ethernet", id: "settings.network.ethernet-enabled",
                               isOn: Bindable(settings.network).dev9EthernetEnabled,
                               line: "For online and LAN play.",
                               info: "Connects the PS2's network adapter, for games with online or LAN play. Many official servers are gone; some games work with private servers.",
                               default: false)
                SettingsPicker("Adapter", id: "settings.network.adapter",
                               selection: Bindable(settings.network).dev9EthDevice,
                               options: networkAdapters.map { (id: $0, title: $0) }, default: "Auto")
                SettingsToggle("Log DHCP", id: "settings.network.log-dhcp",
                               isOn: Bindable(settings.network).dev9EthLogDHCP, default: false)
                SettingsToggle("Log DNS", id: "settings.network.log-dns",
                               isOn: Bindable(settings.network).dev9EthLogDNS, default: false)
            }

            SettingsGroup("DNS") {
                dnsRow("DNS1", id: "settings.network.dns1", mode: Bindable(settings.network).dev9DNS1Mode, address: Bindable(settings.network).dev9DNS1)
                dnsRow("DNS2", id: "settings.network.dns2", mode: Bindable(settings.network).dev9DNS2Mode, address: Bindable(settings.network).dev9DNS2)
            }

            SettingsGroup("Internal DNS", note: "Maps a hostname to an IP. Set a DNS mode to Internal to use these entries.") {
                ForEach(hosts) { host in
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            TextField(settings.localized("Hostname"), text: hostBinding(host).url)
                                .textInputAutocapitalization(.never)
                                .autocorrectionDisabled()
#if ARMSX2_PS2_MODE
                                .ps2TextField(
                                    "settings.network.host.\(host.id)", settings.localized("Hostname"),
                                    text: hostBinding(host).url,
                                    options: [PS2Option(title: settings.localized("Delete")) {
                                        hosts.removeAll { $0.id == host.id }
                                    }]
                                )
#endif
                            Toggle("", isOn: hostBinding(host).enabled).labelsHidden()
#if ARMSX2_PS2_MODE
                                .ps2Toggle("settings.network.host.\(host.id).enabled", settings.localized("Enabled"),
                                           isOn: hostBinding(host).enabled)
#endif
                        }
                        TextField("0.0.0.0", text: hostBinding(host).address)
                            .textInputAutocapitalization(.never)
                            .autocorrectionDisabled()
                            .keyboardType(.numbersAndPunctuation)
                            .font(.caption)
                            .foregroundStyle(.secondary)
#if ARMSX2_PS2_MODE
                            .ps2TextField("settings.network.host.\(host.id).address", settings.localized("Address"),
                                          text: hostBinding(host).address)
#endif
                    }
                }
                .onDelete { hosts.remove(atOffsets: $0) }

                SettingsButton("Add Host", id: "settings.network.add-host", icon: "plus") {
                    hosts.append(DEV9Host(url: "", desc: "", address: "0.0.0.0", enabled: true))
                }
            }

            SettingsGroup("Good to know") {
                SettingsNote("Games still need their own PS2 network setup in their menus.")
            }
        }
        .navigationTitle(settings.localized("Network"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear {
            loadNetworkAdaptersIfNeeded()
            loadHosts()
        }
        .onChange(of: hosts) { _, newHosts in
            guard hasLoadedHosts, newHosts != lastPersistedHosts else {
                return
            }
            scheduleHostSave()
        }
        .onDisappear {
            flushPendingHostSave()
        }
#if canImport(UIKit)
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in
            flushPendingHostSave()
        }
#endif
    }

    @ViewBuilder
    private func ipRow(_ label: String, _ value: Binding<String>) -> some View {
        HStack {
            Text(label)
            Spacer()
            TextField("0.0.0.0", text: value)
                .multilineTextAlignment(.trailing)
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .keyboardType(.numbersAndPunctuation)
                .foregroundStyle(.secondary)
        }
#if ARMSX2_PS2_MODE
        .ps2TextField("settings.network.\(label)", label, text: value)
#endif
    }

    @ViewBuilder
    private func dnsRow(_ label: String, id: String, mode: Binding<String>, address: Binding<String>) -> some View {
        SettingsPicker(label, id: id, selection: mode,
                       options: [(id: "Auto", title: "Auto"), (id: "Manual", title: "Manual"), (id: "Internal", title: "Internal")],
                       default: "Auto")
        ipRow(label + " " + settings.localized("Address"), address)
            .disabled(mode.wrappedValue != "Manual")
            .opacity(mode.wrappedValue == "Manual" ? 1 : 0.5)
    }

    private func hostBinding(_ host: DEV9Host) -> Binding<DEV9Host> {
        Binding(
            get: { hosts.first { $0.id == host.id } ?? host },
            set: { newValue in
                if let index = hosts.firstIndex(where: { $0.id == host.id }) {
                    hosts[index] = newValue
                }
            }
        )
    }

    private func loadHosts() {
        hosts = settings.network.dev9Hosts
        lastPersistedHosts = settings.network.dev9Hosts
        hasLoadedHosts = true
    }

    private func loadNetworkAdaptersIfNeeded() {
        guard networkAdapters.isEmpty else { return }
        var loaded = ARMSX2Bridge.dev9NetworkAdapters()
        if !settings.network.dev9EthDevice.isEmpty,
           !loaded.contains(settings.network.dev9EthDevice) {
            loaded.insert(settings.network.dev9EthDevice, at: 0)
        }
        networkAdapters = loaded
    }

    /// Text fields can publish on every keystroke. Coalescing those writes
    /// avoids repeatedly rewriting every DEV9 host section while typing.
    private func scheduleHostSave() {
        hostSaveTask?.cancel()
        hostSaveTask = Task { @MainActor in
            try? await Task.sleep(for: .milliseconds(400))
            guard !Task.isCancelled else { return }
            saveHosts()
            hostSaveTask = nil
        }
    }

    private func flushPendingHostSave() {
        hostSaveTask?.cancel()
        hostSaveTask = nil
        guard hasLoadedHosts, hosts != lastPersistedHosts else { return }
        saveHosts()
    }

    private func saveHosts() {
        settings.network.saveDEV9Hosts(hosts)
        lastPersistedHosts = hosts
    }
}
