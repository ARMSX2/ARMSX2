// PS2SaveDatabase.swift — saves that players shared in the Apollo Save Database
// SPDX-License-Identifier: GPL-3.0+

#if !ARMSX2_APP_STORE
import Foundation

struct PS2SharedSave: Identifiable, Sendable {
    let id: String
    let title: String
    let detail: String
}

enum PS2SaveDatabase {
    private static let root = URL(string: "https://raw.githubusercontent.com/bucanero/apollo-saves/HEAD/PS2/")!

    /// Each line of a game's list is "00000001.zip=BASLUS-20062GTA30000: GTA3 (GTA3_508480.max)".
    static func saves(serial: String) async throws -> [PS2SharedSave] {
        let folder = serial.uppercased().filter { $0.isLetter || $0.isNumber }
        let (data, response) = try await URLSession.shared.data(from: root.appending(path: "\(folder)/saves.txt"))
        let status = (response as? HTTPURLResponse)?.statusCode
        guard status != 404 else { return [] }
        guard status == 200 else { throw URLError(.badServerResponse) }
        return String(decoding: data, as: UTF8.self).split(whereSeparator: \.isNewline).compactMap { line in
            guard let match = line.wholeMatch(of: /(\d{8}\.zip)=(?:B\S+: +)?(.+?)\s*(?:\(([^()]*\.\w{3})\))?/) else { return nil }
            return PS2SharedSave(id: "\(folder)/\(match.1)", title: String(match.2), detail: String(match.3 ?? ""))
        }
    }

    static func download(_ save: PS2SharedSave) async throws -> URL {
        let (file, response) = try await URLSession.shared.download(from: root.appending(path: save.id))
        guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw URLError(.badServerResponse) }
        return file
    }
}
#endif
