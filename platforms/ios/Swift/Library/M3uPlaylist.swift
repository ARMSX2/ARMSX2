// M3uPlaylist.swift — The discs listed in a game's .m3u playlist
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// One path per line, from the playlist's own folder, read as Android's M3uPlaylist.kt does.
@objc public final class M3uPlaylist: NSObject {
    /// The discs as the playlist writes them. A music playlist has none.
    nonisolated static func lines(atPath path: String) -> [String] {
        let discTypes = FileImportHandler.gameExtensions.subtracting(["m3u", "elf"])
        return String(decoding: FileManager.default.contents(atPath: path) ?? Data(), as: UTF8.self).split(whereSeparator: \.isNewline).map {
            $0.trimmingCharacters(in: .whitespaces.union(["\u{FEFF}"])).replacingOccurrences(of: "\\", with: "/")
        }.filter { !$0.hasPrefix("#") && discTypes.contains(($0 as NSString).pathExtension.lowercased()) }
    }

    /// The listed discs that exist, in the playlist's order. None without the first, as disc 2 would start as another game.
    @objc public nonisolated static func discs(atPath path: String) -> [String] {
        var folders: [String: [String: String]] = [:]
        // A playlist made on Windows can write a name in another case.
        func child(of folder: String, named name: String) -> String? {
            let names = folders[folder] ?? {
                let names = (try? FileManager.default.contentsOfDirectory(atPath: folder)) ?? []
                return Dictionary(names.map { ($0.lowercased(), $0) } + names.map { ($0, $0) }) { $1 }
            }()
            folders[folder] = names
            return (names[name] ?? names[name.lowercased()]).map { (folder as NSString).appendingPathComponent($0) }
        }
        var discs: [String] = []
        for line in lines(atPath: path) {
            var disc: String? = (path as NSString).deletingLastPathComponent
            for part in line.split(separator: "/") where part != "." {
                disc = disc.flatMap { part == ".." ? ($0 as NSString).deletingLastPathComponent : child(of: $0, named: String(part)) }
            }
            if let disc, !URL(fileURLWithPath: disc).hasDirectoryPath {
                if !discs.contains(disc) { discs.append(disc) }
            } else if discs.isEmpty {
                return []
            }
        }
        return discs
    }
}
