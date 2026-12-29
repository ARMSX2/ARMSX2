// SettingsSearch.swift — finds a settings row by its name or by everyday words
// SPDX-License-Identifier: GPL-3.0+

import Foundation

struct SettingsSearchEntry {
    let title: String
    let pane: SettingsPane
    let row: String
    /// One localizable text with commas, such as "blurry, sharp, pixelated".
    let words: String

    init(_ title: String, _ pane: SettingsPane, row: String, words: String = "") {
        self.title = title
        self.pane = pane
        self.row = row
        self.words = words
    }
}

@MainActor
enum SettingsSearch {
    static var all: [SettingsSearchEntry] {
        (rootPages + emulation + controls + look + pages)
            .filter { $0.pane != .discord || SettingsPane.rootCases.contains(.discord) }
    }

    private static let rootPages = SettingsPane.rootCases.map {
        SettingsSearchEntry($0.title, $0, row: "")
    }

    /// Every typed word has to match, in English or the app language. Expert pages come last.
    static func results(for query: String) -> [SettingsSearchEntry] {
        let typed = query.split(whereSeparator: \.isWhitespace).map(String.init)
        guard !typed.isEmpty else { return [] }
        let settings = SettingsStore.shared
        var titleHits: [SettingsSearchEntry] = []
        var wordHits: [SettingsSearchEntry] = []
        for entry in all {
            let title = entry.title + " " + settings.localized(entry.title)
            // Foundation answers an empty key with something other than an empty text.
            let words = entry.words.isEmpty ? "" : entry.words + " " + settings.localized(entry.words)
            if typed.allSatisfy(title.localizedStandardContains) {
                titleHits.append(entry)
            } else if typed.allSatisfy((title + " " + words).localizedStandardContains) {
                wordHits.append(entry)
            }
        }
        let common = wordHits.filter { SettingsPane.rootCases.contains($0.pane) }
        let expert = wordHits.filter { !SettingsPane.rootCases.contains($0.pane) }
        return titleHits + common + expert
    }
}
