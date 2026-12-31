// ReportForm.swift — what the tester picks and types in the report sheet, and the English block it adds to summary.md
// SPDX-License-Identifier: GPL-3.0+

import Foundation

// Raw values are the English text that goes into the report; the sheet localizes only what it shows.
enum ReportKind: String, CaseIterable, Identifiable, Codable {
    case crash = "Crash"
    case freeze = "Freeze"
    case wontBoot = "Won't boot"
    case graphics = "Graphics glitch"
    case slow = "Slow / stutter"
    case audio = "Audio"
    case controls = "Controls"
    case save = "Save problem"
#if !ARMSX2_APP_STORE
    case jit = "JIT won't enable"
#endif
    case setup = "BIOS / setup"

    var id: String { rawValue }
}

enum ReportPlace: String, CaseIterable, Identifiable, Codable {
    case boot = "Boot / BIOS"
    case menu = "Menu"
    case inGame = "In-game"
    case cutscene = "Cutscene / FMV"
    case loading = "Loading"
    case saving = "Saving"
    case library = "Library"
    case settings = "Settings"

    var id: String { rawValue }
}

struct ReportForm: Equatable, Codable {
    static let fieldLimit = 2000

    var kinds: [ReportKind] = []
    var place: ReportPlace?
    var whatHappened = ""
    var scene = ""

    var isEmpty: Bool { markdownBlock().isEmpty }

    func markdownBlock() -> String {
        var lines: [String] = []
        let kindText = ReportKind.allCases.filter(kinds.contains).map(\.rawValue).joined(separator: ", ")
        if !kindText.isEmpty { lines.append("What happened: \(kindText)") }
        if let place { lines.append("Where: \(place.rawValue)") }
        for (name, value) in [("Details", whatHappened), ("Level or scene", scene)] {
            let text = Self.clean(value)
            if !text.isEmpty { lines.append("\(name): \(text)") }
        }
        return lines.isEmpty ? "" : lines.joined(separator: "\n") + "\n\n"
    }

    // One line per field, counted in Characters so a cut never lands inside a grapheme cluster.
    private static func clean(_ text: String) -> String {
        String(text.split(whereSeparator: \.isWhitespace).joined(separator: " ").prefix(fieldLimit))
    }
}

struct ReportExtras: Sendable {
    var form = ReportForm()
    var photoJPEG: Data?
    var pausedFramePNG: Data?
    var crashFiles: [URL] = []
    var capture: GSCaptureFiles?
    var saveState: GSCaptureState?
    /// summary.md's Graphics capture block, empty without one.
    var captureSummary = ""
}

/// The form as last typed, kept until it is shared: closing the sheet, or a game that crashes on resume after a
/// capture, must not take the tester's words with it. The next sheet for the same session gets them back.
enum ReportDraft {
    private static let key = "ARMSX2ReportDraft"
    private struct Stored: Codable {
        let session: String
        let saved: Date
        let form: ReportForm
    }

    static func save(_ form: ReportForm, session: String) {
        guard !form.isEmpty, let data = try? JSONEncoder().encode(Stored(session: session, saved: Date(), form: form)) else { return }
        UserDefaults.standard.set(data, forKey: key)
    }

    /// The draft for this session, at most a day old.
    static func restore(session: String) -> ReportForm? {
        guard let data = UserDefaults.standard.data(forKey: key),
              let stored = try? JSONDecoder().decode(Stored.self, from: data),
              stored.session == session, Date().timeIntervalSince(stored.saved) < 86_400 else { return nil }
        return stored.form
    }

    static func clear(session: String) {
        if restore(session: session) != nil { UserDefaults.standard.removeObject(forKey: key) }
    }
}
