// PadMacroLibrary.swift — the saved macros, and the file they travel in
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers

@MainActor
@Observable
final class PadMacroLibrary {
    static let shared = PadMacroLibrary()
    static let limit = 48
    private static let key = "ARMSX2iOSPadMacros"

    private(set) var macros: [PadMacro] {
        didSet { UserDefaults.standard.set(try? JSONEncoder().encode(macros), forKey: Self.key) }
    }

    var isFull: Bool { macros.count >= Self.limit }

    private init() {
        macros = UserDefaults.standard.data(forKey: Self.key)
            .flatMap { try? JSONDecoder().decode([PadMacro].self, from: $0) }.map(PadMacro.cleaned) ?? []
    }

    var freeName: String {
        let name = SettingsStore.shared.localized("Macro"), taken = Set(macros.map(\.name))
        return ([name] + (2...Self.limit + 1).map { "\(name) \($0)" }).first { !taken.contains($0) } ?? name
    }

    subscript(id: UUID?) -> PadMacro? { macros.first { $0.id == id } }

    func save(_ macro: PadMacro) {
        if let index = macros.firstIndex(where: { $0.id == macro.id }) {
            macros[index] = macro
        } else if !isFull {
            macros.append(macro)
        }
    }

    func delete(_ macro: PadMacro) { macros.removeAll { $0.id == macro.id } }

    func deleteAll() { macros = [] }

    /// Keeps the player's own version of a macro that is already here.
    @discardableResult
    func add(_ new: [PadMacro]) -> Bool {
        let known = Set(macros.map(\.id))
        let added = PadMacro.cleaned(new).filter { !known.contains($0.id) }.prefix(Self.limit - macros.count)
        macros += added
        return !added.isEmpty
    }
}

struct PadMacroFile: FileDocument {
    static let readableContentTypes = [UTType.json]
    let macros: [PadMacro]

    init(_ macros: [PadMacro]) { self.macros = macros }

    init(configuration: ReadConfiguration) throws {
        try self.init(configuration.file.regularFileContents ?? Data())
    }

    init(_ data: Data) throws {
        macros = try PadMacro.cleaned(JSONDecoder().decode([PadMacro].self, from: data))
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        try FileWrapper(regularFileWithContents: JSONEncoder().encode(macros))
    }
}
