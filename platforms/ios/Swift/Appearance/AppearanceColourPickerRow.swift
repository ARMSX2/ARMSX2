// SPDX-License-Identifier: GPL-3.0+
import SwiftUI

// Localize the palette catalogue once per language, not once for
// each colour row on every slider/focus update. Only value data is retained.
@MainActor
enum AppearancePaletteOptions {
    private static var language: AppLanguage?
    private static var required: [(id: ThemePalette, title: String)] = []
    private static var optional: [(id: ThemePalette?, title: String)] = []

    private static func prepare(_ selectedLanguage: AppLanguage) {
        guard language != selectedLanguage else { return }
        language = selectedLanguage
        required = ThemePalette.allCases.map { ($0, selectedLanguage.localized($0.title)) }
        optional = required.map { (Optional($0.id), $0.title) }
    }

    static func palettes(_ language: AppLanguage) -> [(id: ThemePalette, title: String)] {
        prepare(language)
        return required
    }

    static func optionalPalettes(_ language: AppLanguage, emptyTitle: String) -> [(id: ThemePalette?, title: String)] {
        prepare(language)
        return [(nil, language.localized(emptyTitle))] + optional
    }
}

/// A menu with arrows beside it that step through its choices, and room for a "+".
struct AppearanceStepPickerRow<Value: Hashable>: View {
    let title: String
    let id: String
    @Binding var selection: Value
    let options: [(id: Value, title: String)]
    var icon: (Value) -> String? = { _ in nil }
    var preview: Color?
    var addCustom: (() -> Void)?
    @Environment(\.isEnabled) private var isEnabled

    var body: some View {
        let settings = SettingsStore.shared
        let index = options.firstIndex { $0.id == selection } ?? 0
        let chosen = options.indices.contains(index) ? options[index].title : ""
        HStack(spacing: 8) {
            VStack(alignment: .leading, spacing: 4) {
                HStack(spacing: 8) {
                    if let preview { Circle().fill(preview).frame(width: 12, height: 12) }
                    Text(title)
                }
                .opacity(isEnabled ? 1 : 0.5)
                .accessibilityHidden(true)
                Menu {
                    Picker(title, selection: $selection) {
                        ForEach(options, id: \.id) { option in
                            if let icon = icon(option.id) {
                                Label(option.title, systemImage: icon).tag(option.id)
                            } else {
                                Text(option.title).tag(option.id)
                            }
                        }
                    }
                    .pickerStyle(.inline)
                    .labelsHidden()
                } label: {
                    HStack(spacing: 4) {
                        Text(chosen).lineLimit(1).minimumScaleFactor(0.75)
                        Image(systemName: "chevron.up.chevron.down").font(.footnote)
                    }
                    .contentShape(Rectangle().inset(by: -10))
                }
                .settingsMenuTint()
                .accessibilityLabel(title)
                .accessibilityValue(chosen)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .controllerAccessibilityOptionsPickerTarget(id: id, label: title, selection: $selection, options: options)

            SettingsValueStepButtons(
                previousAccessibilityLabel: settings.localized("Previous") + ", " + title,
                nextAccessibilityLabel: settings.localized("Next") + ", " + title,
                canSelectPrevious: index > 0,
                canSelectNext: index + 1 < options.count,
                selectPrevious: { select(index - 1) },
                selectNext: { select(index + 1) }
            )
            if let addCustom {
                let label = settings.localized("Add Custom Colour") + ", " + title
                Button(action: addCustom) {
                    Image(systemName: "plus")
                        .font(.caption.weight(.bold))
                        .frame(width: 28, height: 28)
                }
                .buttonStyle(.bordered)
                .buttonBorderShape(.circle)
                .accessibilityLabel(label)
                .controllerAccessibilityActionTarget(id: id + ".custom", label: label, action: addCustom)
                .controllerAccessibilityTargetID(id + ".custom")
            }
        }
        .settingsRow(id)
    }

    private func select(_ index: Int) {
        guard options.indices.contains(index) else { return }
        selection = options[index].id
        UISelectionFeedbackGenerator().selectionChanged()
    }
}
