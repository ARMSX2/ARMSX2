// PS2SettingsRows.swift — how the app's settings rows hand themselves to PS2 Mode's lists
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import SwiftUI

private struct PS2CollectorKey: EnvironmentKey {
    static let defaultValue: PS2Controller? = nil
}

extension EnvironmentValues {
    /// Set while a pane is laid out only for PS2 Mode to read its rows. Nil on every screen that shows,
    /// the sheets such a pane opens included.
    var ps2Collector: PS2Controller? {
        get { isPresented ? nil : self[PS2CollectorKey.self] }
        set { self[PS2CollectorKey.self] = newValue }
    }
}

/// The rows of a pane from top to bottom, and the ids the pane itself says it shows.
struct PS2SettingsRows: PreferenceKey {
    struct Value: Equatable {
        var nodes: [PS2Node] = []
        var order: [String] = []

        // Never the same: the rows hold closures, and the newest have to arrive.
        static func == (_: Value, _: Value) -> Bool { false }
    }

    static var defaultValue: Value { Value() }

    static func reduce(value: inout Value, nextValue: () -> Value) {
        let next = nextValue()
        value.nodes += next.nodes
        value.order += next.order
    }
}

private struct PS2RowModifier: ViewModifier {
    let id: String?
    let title: String
    let value: String?
    let options: @MainActor (PS2Controller) -> [PS2Option]
    let kind: @MainActor (PS2Controller) -> PS2Node.Kind
    @Environment(\.ps2Collector) private var collector
    @Environment(\.isEnabled) private var isEnabled
    @Environment(\.settingsRowDetails) private var details
    @Environment(\.controllerAccessibilityInheritedTargetID) private var inheritedID

    @ViewBuilder
    func body(content: Content) -> some View {
        if let collector {
            let value = value
            let row = PS2Node(key: id ?? inheritedID ?? title, title: title, kind: kind(collector), value: { value },
                              details: rowDetails(details.line, details.info), options: options(collector), isEnabled: isEnabled)
            // In place of what the views inside publish, so a row is listed once.
            content.transformPreference(PS2SettingsRows.self) { $0.nodes = [row] }
        } else {
            content
        }
    }
}

private struct PS2RowDetailsModifier: ViewModifier {
    let value: String?
    let details: String?
    @Environment(\.ps2Collector) private var collector

    @ViewBuilder
    func body(content: Content) -> some View {
        if collector != nil {
            let (value, details) = (value, details)
            content.transformPreference(PS2SettingsRows.self) { rows in
                for index in rows.nodes.indices {
                    if let value { rows.nodes[index].value = { value } }
                    if let details { rows.nodes[index].details = details }
                }
            }
        } else {
            content
        }
    }
}

@MainActor
private func rowDetails(_ texts: String?...) -> String? {
    let shown = texts.compactMap { $0.map(SettingsStore.shared.localized) }.filter { !$0.isEmpty }
    return shown.isEmpty ? nil : shown.joined(separator: " ")
}

extension PS2Option {
    /// Types a number the steps of its row skip.
    @MainActor
    static func typedValue(_ title: String, _ text: String, _ controller: PS2Controller,
                           done: @escaping @MainActor (String) -> Void) -> PS2Option {
        PS2Option(title: ps2Text("Type a Value")) { [weak controller] in controller?.type(title, text, done: done) }
    }
}

extension View {
    /// Lists this view in PS2 Mode, under its own id or the one `settingsRow` gives it.
    func ps2Row(_ id: String? = nil, _ title: String, value: String? = nil,
                options: @escaping @MainActor (PS2Controller) -> [PS2Option] = { _ in [] },
                _ kind: @escaping @MainActor (PS2Controller) -> PS2Node.Kind) -> some View {
        modifier(PS2RowModifier(id: id, title: title, value: value, options: options, kind: kind))
    }

    /// Text that is read, not chosen: `title`, and `value` after it.
    func ps2Line(_ title: String, _ value: String? = nil, style: PS2Node.LineStyle = .body) -> some View {
        let text = [title, value ?? ""].filter { !$0.isEmpty }.joined(separator: ": ")
        return ps2Row("line.\(text)", text) { _ in .line(style) }
    }

    func ps2TextField(_ id: String, _ title: String, text: Binding<String>, options: [PS2Option] = []) -> some View {
        ps2Row(id, title, value: text.wrappedValue, options: { _ in options }) { _ in
            .setting(.text(get: { text.wrappedValue }, set: { text.wrappedValue = $0 }))
        }
    }

    func ps2Toggle(_ id: String?, _ title: String, isOn: Binding<Bool>) -> some View {
        ps2Row(id, title, value: SettingsStore.shared.localized(isOn.wrappedValue ? "On" : "Off")) { _ in
            .setting(.toggle(get: { isOn.wrappedValue }, set: { isOn.wrappedValue = $0 }))
        }
    }

    func ps2Choice<Selection: Hashable>(
        _ id: String?, _ title: String, selection: Binding<Selection>, options: [(id: Selection, title: String)]
    ) -> some View {
        ps2Row(id, title, value: options.first { $0.id == selection.wrappedValue }?.title) { _ in
            .setting(.choice(
                labels: options.map(\.title),
                get: { options.firstIndex { $0.id == selection.wrappedValue } ?? 0 },
                set: { if options.indices.contains($0) { selection.wrappedValue = options[$0].id } }
            ))
        }
    }

    /// A row made for the app's own controller focus: stepped, done, or only read.
    func ps2Target(_ id: String?, _ title: String, value: String?,
                   activate: (() -> Void)?, increment: (() -> Void)?, decrement: (() -> Void)?) -> some View {
        ps2Row(id, title, value: value) { _ in
            if let increment, let decrement { return .setting(.step { $0 > 0 ? increment() : decrement() }) }
            guard let activate else { return .line(.body) }
            return .action { activate() }
        }
    }

    /// A menu button's actions, as the options PS2 Mode shows over its list.
    func ps2Menu(_ id: String, _ title: String, _ options: [PS2Option]) -> some View {
        ps2Row(id, title) { controller in .action { [weak controller] in controller?.show(title, options) } }
    }

    /// The `line` and `info` a row shows, and its `value` where that says more than On or Off.
    func ps2Details(_ line: String?, _ info: String? = nil, value: String? = nil) -> some View {
        modifier(PS2RowDetailsModifier(value: value.map(SettingsStore.shared.localized), details: rowDetails(line, info)))
    }

    /// The one in use of a list of actions.
    func ps2Selected(_ isSelected: Bool, _ line: String? = nil, _ info: String? = nil) -> some View {
        ps2Details(line, info, value: isSelected ? "On" : nil)
    }
}
#endif
