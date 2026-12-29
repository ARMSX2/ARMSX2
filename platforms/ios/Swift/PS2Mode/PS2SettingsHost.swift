// PS2SettingsHost.swift — the app's settings panes as PS2 Mode's lists
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Observation
import SwiftUI

/// The app's own settings panes, and the pages of a game's settings, laid out of sight while a list of
/// PS2 Mode shows their rows. What a row does, what it is called and when it is there stay the app's, so
/// both always agree.
struct PS2SettingsHost: View {
    /// What fills one open list: the rows its pane shows now.
    @MainActor
    final class Source: Identifiable {
        /// Nil for a page that is not one of the app's panes.
        let pane: SettingsPane?
        fileprivate let content: @MainActor () -> AnyView
        fileprivate private(set) weak var controller: PS2Controller?
        fileprivate private(set) var nodes: [PS2Node] = []
        /// The ids the pane says it shows; `checkAll` holds the rows against it.
        fileprivate private(set) var order: [String] = []
        private var values: [String: @MainActor () -> String?] = [:]
        /// Where the cursor starts, for a link to one row of a pane.
        private var firstRow: String?

        fileprivate init(_ pane: SettingsPane?, at row: String? = nil, _ controller: PS2Controller, _ content: @escaping @MainActor () -> AnyView) {
            (self.pane, firstRow, self.controller, self.content) = (pane, row, controller, content)
        }

        fileprivate func fill(_ rows: PS2SettingsRows.Value) {
            var seen: [String: Int] = [:]
            values = [:]
            nodes = rows.nodes.map { row in
                // The cursor is kept by key, so two rows never share one.
                let count = seen[row.key, default: 0] + 1
                seen[row.key] = count
                let key = count == 1 ? row.key : "\(row.key)#\(count)"
                var node = PS2Node(key: key, title: row.title, kind: row.kind, details: row.details,
                                   options: row.options, art: row.art, isEnabled: row.isEnabled)
                // Through the source, so a row being edited reads what it is now.
                values[key] = row.value
                node.value = { [weak self] in self?.values[key]?() }
                return node
            }
            order = rows.order
            guard let level = controller?.levels.last, level.folder.pane === self else { return }
            controller?.reload()
            if let row = firstRow, let index = level.children.firstIndex(where: { $0.key == row }) {
                level.focus = index
                firstRow = nil
            } else if level.focused?.isLine != false, let index = level.children.firstIndex(where: { !$0.isLine }) {
                level.focus = index
            }
        }

        fileprivate func clear() { (nodes, order, values) = ([], [], [:]) }
    }

    @MainActor
    @Observable
    fileprivate final class Open {
        /// The panes of the open lists. They stay laid out under the lists above them.
        var sources: [Source] = []
        /// A pane shown as the app shows it, over PS2 Mode.
        var screen: SettingsPane?
    }

    fileprivate static let open = Open()
    /// Laid out as a canvas, with nothing to list. PS2 Mode has lists of its own for them.
    fileprivate static let screens: Set<SettingsPane> = [.shaders, .skinBrowser]
    static var page: @MainActor (SettingsPane) -> PS2Node? = { _ in nil }

    let controller: PS2Controller
    @Environment(\.menuControllerInputRouter) private var controllerInput

    private var sources: [Source] { Self.open.sources.filter { $0.controller === controller } }

    var body: some View {
        Color.clear
            .overlay(alignment: .top) {
                ZStack(alignment: .top) {
                    ForEach(sources) { source in
                        source.content()
                            .environment(\.openSettingsPane) { [controller] pane, row in
                                Self.show(pane, at: row, controller)
                            }
                            .onPreferenceChange(PS2SettingsRows.self) { rows in
                                MainActor.assumeIsolated { source.fill(rows) }
                            }
                    }
                }
                .environment(\.ps2Collector, controller)
                .frame(width: 390)
                .fixedSize(horizontal: false, vertical: true)
            }
            .clipped()
            .opacity(0)
            .allowsHitTesting(false)
            .accessibilityHidden(true)
            .fullScreenCover(item: Bindable(Self.open).screen) { pane in
                PS2SettingsScreen(pane: pane, controllerInput: controllerInput) { Self.open.screen = nil }
                    .appStatusBarHidden()
            }
            .task(id: sources.isEmpty && Self.open.screen == nil) { await watchSheets() }
    }

    /// Sheets a pane opens show over PS2 Mode and take the controller there, which its capture would keep
    /// from them. SwiftUI does not tell what is presented, so this looks five times a second.
    private func watchSheets() async {
        guard let controllerInput, !sources.isEmpty || Self.open.screen != nil else { return }
        let mine = MenuControllerNavigationCaptureOwner.ps2Mode, system = "ps2-mode.system-sheet"
        var last = Cover.none
        func take(_ cover: Cover) {
            guard cover != last else { return }
            if cover == .app {
                controllerInput.setNavigationCaptured(false, owner: mine, priority: 100)
                controllerInput.claimPresentedNavigationFocus()
            } else if last == .app {
                controllerInput.setNavigationCaptured(controllerInput.isMenuActive, owner: mine, priority: 100)
            }
            // Alerts and file pickers of the system take touch only; the list under them must not move.
            controllerInput.setNavigationCaptured(cover == .system, owner: system, priority: 110)
            last = cover
        }
        while !Task.isCancelled {
            take(Self.cover())
            try? await Task.sleep(for: .milliseconds(200))
        }
        take(.none)
    }

    private enum Cover { case none, app, system }

    private static func cover() -> Cover {
        let windows = UIApplication.shared.appWindowScene?.windows ?? []
        guard var top = windows.lazy.compactMap({ $0.rootViewController?.presentedViewController })
            .first(where: { !$0.isBeingDismissed }) else { return .none }
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        let isSystem = top is UIAlertController || top is UIActivityViewController || holdsFilePicker(top)
        return isSystem ? .system : .app
    }

    /// In a SwiftUI sheet the picker is a child of the sheet's own controller.
    private static func holdsFilePicker(_ controller: UIViewController) -> Bool {
        controller is UIDocumentPickerViewController || controller.children.contains(where: holdsFilePicker)
    }
}

// MARK: The lists

extension PS2SettingsHost {
    /// System Configuration's list: the app's settings root, each pane a folder of its rows.
    @MainActor
    static func folders(_ controller: PS2Controller) -> [PS2Node] {
        SettingsPane.rootCases.map { pane in
            PS2Node(key: "settings.root.\(pane.rawValue)", title: SettingsStore.shared.localized(pane.title),
                    kind: kind(pane, controller))
        }
    }

    @MainActor
    static func inAppSettings(_ pane: SettingsPane) -> PS2Option {
        PS2Option(title: ps2Text("Open in App Settings")) { open.screen = pane }
    }

    /// How a link to `pane` opens it; `more` follows its rows.
    @MainActor
    static func kind(_ pane: SettingsPane, at row: String? = nil, _ controller: PS2Controller, more: @escaping @MainActor () -> [PS2Node] = { [] }) -> PS2Node.Kind {
        guard !screens.contains(pane) else { return page(pane)?.kind ?? .action { open.screen = pane } }
        let source = Source(pane, at: row, controller) { AnyView(SettingsDestination(pane: pane)) }
        // A controller's buttons have a page of their own; `source` still holds all the pane shows.
        let mapping = pane == .gameController ? PS2Controls(controller).node() : nil
        let folder = folder(source) { rows in
            guard let mapping, !rows.isEmpty else { return rows + (rows.isEmpty ? [] : more()) }
            return [mapping] + rows.filter { !$0.key.hasPrefix(PS2Controls.replaced) }
        }
        folder.tools = { [inAppSettings(pane)] }
        return .folder(folder)
    }

    /// A list of the rows `content` shows, as `rows` passes them on.
    @MainActor
    static func folder(_ controller: PS2Controller, rows: @escaping @MainActor ([PS2Node]) -> [PS2Node], content: @escaping @MainActor () -> some View) -> PS2Folder {
        folder(Source(nil, controller) { AnyView(content()) }, rows)
    }

    @MainActor
    private static func folder(_ source: Source, _ rows: @escaping @MainActor ([PS2Node]) -> [PS2Node]) -> PS2Folder {
        let folder = PS2Folder { rows(source.nodes) }
        folder.pane = source
        folder.onOpen = {
            open.sources.removeAll { $0 === source || $0.controller == nil }
            open.sources.append(source)
        }
        folder.onClose = {
            open.sources.removeAll { $0 === source }
            source.clear()
        }
        return folder
    }

    @MainActor
    private static func show(_ pane: SettingsPane, at row: String?, _ controller: PS2Controller) {
        switch kind(pane, at: row, controller) {
        case .action(let action): action()
        case let kind:
            controller.push(PS2Node(key: "settings.pane.\(pane.rawValue)", title: SettingsStore.shared.localized(pane.title),
                                    kind: kind))
        }
    }
}

/// The Settings tab at one pane; Back from it closes it.
private struct PS2SettingsScreen: View {
    let controllerInput: MenuControllerInputRouter?
    let close: @MainActor () -> Void
    @State private var path: [SettingsPane]

    init(pane: SettingsPane, controllerInput: MenuControllerInputRouter?, close: @escaping @MainActor () -> Void) {
        (self.controllerInput, self.close) = (controllerInput, close)
        _path = State(initialValue: [pane])
    }

    var body: some View {
#if targetEnvironment(macCatalyst)
        NavigationStack {
            SettingsDestination(pane: path.first)
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button(SettingsStore.shared.localized("Done"), action: close)
                    }
                }
        }
#else
        SettingsRootView(navigationPath: $path, onNavigationPathActivityChanged: { if !$0 { close() } },
                         controllerInput: controllerInput)
            .background(Color(uiColor: .systemGroupedBackground))
#endif
    }
}

#if targetEnvironment(simulator)
// MARK: The check

extension PS2SettingsHost {
    private struct Found {
        var rows: [PS2Node] = []
        var order: [String] = []
        var keys: Set<String> { Set(rows.map(\.key)) }
    }

    /// Opens every pane in turn and logs how many of the app's search entries its lists reach, and which
    /// they miss, then changes three settings from both sides.
    @MainActor
    static func checkAll(_ controller: PS2Controller) async {
        let depth = controller.levels.count
        let root = PS2Folder { folders(controller) }
        controller.push(PS2Node(key: "settings.check", title: "", kind: .folder(root)), sound: nil)
        defer { controller.close(to: depth) }
        let top = folders(controller)
        var found: [SettingsPane: Found] = [:]
        for node in top { await visit(node, controller, &found) }

        let all = SettingsSearch.all
        func isReached(_ entry: SettingsSearchEntry) -> Bool {
            if screens.contains(entry.pane) { return top.contains { $0.key == "settings.root.\(entry.pane.rawValue)" } }
            guard let pane = found[entry.pane], !pane.rows.isEmpty else { return false }
            return entry.row.isEmpty || pane.keys.contains(entry.row)
        }
        let missing = all.filter { !isReached($0) }
        ps2ModeLog("settings: \(all.count - missing.count) of \(all.count) search entries reached, "
            + "\(found.count) panes, \(found.values.reduce(0) { $0 + $1.rows.count }) rows")
        for entry in missing {
            let why = found[entry.pane] == nil ? "its pane was never opened"
                : found[entry.pane]?.order.contains(entry.row) == true ? "BUG: the app shows it, the list does not"
                : "the app hides it as things are now"
            ps2ModeLog("settings: missing \"\(entry.title)\" (\(entry.pane.rawValue), \(entry.row)): \(why)")
        }
        for (pane, rows) in found.sorted(by: { $0.key.rawValue < $1.key.rawValue }) {
            let lost = rows.order.filter { !rows.keys.contains($0) }
            if !lost.isEmpty { ps2ModeLog("settings: \(pane.rawValue) shows but does not list \(lost)") }
            let twice = rows.keys.filter { $0.contains("#") && !$0.hasPrefix("line.") }
            if !twice.isEmpty { ps2ModeLog("settings: \(pane.rawValue) lists twice \(twice.sorted())") }
        }
        await checkBothWays(controller)
    }

    @MainActor
    private static func visit(_ node: PS2Node, _ controller: PS2Controller, _ found: inout [SettingsPane: Found]) async {
        guard let source = node.folder?.pane, let pane = source.pane, found[pane] == nil else { return }
        let depth = controller.levels.count
        controller.push(node, sound: nil)
        let seconds = await settle(source)
        found[pane] = Found(rows: source.nodes, order: source.order)
        ps2ModeLog("settings: \(pane.rawValue): \(source.nodes.count) rows in \(seconds) s")
        for child in source.nodes { await visit(child, controller, &found) }
        controller.close(to: depth)
    }

    /// Waits until the rows have not changed for 0.3 s, at most 4.
    @MainActor
    private static func settle(_ source: Source) async -> Double {
        var keys: [String] = [], same = 0
        for step in 1...80 {
            try? await Task.sleep(for: .milliseconds(50))
            let now = source.nodes.map(\.key)
            same = now == keys && !now.isEmpty ? same + 1 : 0
            keys = now
            if same == 6 { return Double(step) / 20 }
        }
        return 4
    }

    /// A switch, a list and a number of Frame Pacing: changed through the list and read from the store,
    /// changed in the store and read through the list, and put back.
    @MainActor
    private static func checkBothWays(_ controller: PS2Controller) async {
        let settings = SettingsStore.shared, depth = controller.levels.count
        guard let pane = folders(controller).first(where: { $0.folder?.pane?.pane == .framePacing }),
              let source = pane.folder?.pane else { return ps2ModeLog("settings: FAIL no Frame Pacing") }
        controller.push(pane, sound: nil)
        _ = await settle(source)
        func node(_ key: String) -> PS2Node? { source.nodes.first { $0.key == "settings.frame-pacing.\(key)" } }
        func report<T: Equatable>(_ name: String, _ old: T, _ new: T, _ store: ReferenceWritableKeyPath<SettingsStore, T>,
                                  set: (T) -> Void, get: () -> T?) async {
            let before = node(name)?.value()
            set(new)
            let toStore = settings[keyPath: store] == new
            settings[keyPath: store] = old
            try? await Task.sleep(for: .milliseconds(400))
            let toList = get() == old && node(name)?.value() == before
            settings[keyPath: store] = new
            try? await Task.sleep(for: .milliseconds(400))
            let toListAgain = get() == new && node(name)?.value() != before
            settings[keyPath: store] = old
            let passed = toStore && toList && toListAgain && settings[keyPath: store] == old
            ps2ModeLog("settings: \(passed ? "PASS" : "FAIL") \(name) both ways (to store \(toStore), to list \(toList && toListAgain))")
        }

        let sync = settings.syncToHostRefresh, skip = settings.frameSkip, queue = settings.vsyncQueueSize
        await report("sync-to-host-refresh", sync, !sync, \.syncToHostRefresh, set: {
            if case .toggle(_, let set)? = node("sync-to-host-refresh")?.editor { set($0) }
        }, get: {
            if case .toggle(let get, _)? = node("sync-to-host-refresh")?.editor { get() } else { nil }
        })
        let skips = SettingsOptions.frameSkip.map(\.id)
        await report("frame-skip", skip, skips.first { $0 != skip } ?? skip, \.frameSkip, set: { new in
            if case .choice(_, _, let set)? = node("frame-skip")?.editor, let index = skips.firstIndex(of: new) { set(index) }
        }, get: {
            if case .choice(_, let get, _)? = node("frame-skip")?.editor { skips[get()] } else { nil }
        })
        await report("queue-size", queue, queue > 2 ? queue - 1 : queue + 1, \.vsyncQueueSize, set: {
            if case .range(_, _, _, let set, _)? = node("queue-size")?.editor { set(Double($0)) }
        }, get: {
            if case .range(_, _, let get, _, _)? = node("queue-size")?.editor { Int(get()) } else { nil }
        })
        controller.close(to: depth)
    }
}
#endif
#endif
