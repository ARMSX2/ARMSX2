// SPDX-License-Identifier: GPL-3.0+

import Foundation
import UIKit

@MainActor
enum ARMSX2DeepLinkHandler {
    private static let supportedSchemes: Set<String> = ["armsx2", "armsx2-ios", "armsx2ios"]

    @discardableResult
    static func handle(_ url: URL) -> Bool {
        guard let scheme = url.scheme?.lowercased(), supportedSchemes.contains(scheme) else {
            return false
        }

        let route = routeComponents(for: url)
        if route.contains("library") || route.contains("export-library") || route.contains("games") {
            exportLibrary(from: url)
            return true
        }

        if route.contains("launch") || route.contains("boot") || route.contains("play") {
            launchGame(from: url)
            return true
        }

        showMessage(SettingsStore.shared.localized(format: "This link does not work in ARMSX2: %@", url.absoluteString))
        NSLog("[ARMSX2 iOS DeepLink] unsupported url=%@", url.absoluteString)
        return true
    }

    static func launchURL(forISO isoName: String) -> String {
        "armsx2://launch?game=\(percentEncoded(isoName))"
    }

    private static func routeComponents(for url: URL) -> Set<String> {
        var components: [String] = []
        if let host = url.host, !host.isEmpty {
            components.append(host)
        }
        components.append(contentsOf: url.pathComponents.filter { $0 != "/" })
        return Set(components.map { $0.lowercased() })
    }

    /// Already decoded on both paths. Decoding again reads a literal % as a new escape.
    private static func queryValue(_ names: [String], in url: URL) -> String? {
        if let components = URLComponents(url: url, resolvingAgainstBaseURL: false) {
            for name in names {
                if let value = components.queryItems?.first(where: { $0.name.caseInsensitiveCompare(name) == .orderedSame })?.value,
                   !value.isEmpty {
                    return value
                }
            }
        }

        // Some frontends send callback URLs without percent-encoding (for example,
        // callback=ludihub://armsx2-callback). Parse the raw query as a fallback.
        let wantedNames = Set(names.map { $0.lowercased() })
        guard let query = url.query else {
            return nil
        }

        for item in query.split(separator: "&", omittingEmptySubsequences: false) {
            let parts = item.split(separator: "=", maxSplits: 1, omittingEmptySubsequences: false)
            guard parts.count == 2 else {
                continue
            }

            let key = String(parts[0]).removingPercentEncoding ?? String(parts[0])
            guard wantedNames.contains(key.lowercased()) else {
                continue
            }

            let rawValue = String(parts[1])
            let value = rawValue.removingPercentEncoding ?? rawValue
            if !value.isEmpty {
                return value
            }
        }

        return nil
    }

    private static func exportLibrary(from url: URL) {
        guard let callback = queryValue(["callback", "callback_url", "return", "return_url", "x-success"], in: url) else {
            showMessage(SettingsStore.shared.localized("The game list could not be sent."))
            NSLog("[ARMSX2 iOS DeepLink] library export missing callback url=%@", url.absoluteString)
            return
        }

        // The link chose this callback, so RootView confirms the destination first.
        AppState.shared.pendingLibraryExport = callback
        NSLog("[ARMSX2 iOS DeepLink] library export awaiting confirmation")
    }

    static func performLibraryExport(callback: String) async {
        let payload = await libraryPayload()
        let gameCount = payload["gameCount"] as? Int ?? 0
        do {
            let data = try JSONSerialization.data(withJSONObject: payload, options: [.sortedKeys])
            let encoded = base64URLEncoded(data)
            guard let callbackURL = callbackURL(base: callback, payload: encoded) else {
                showMessage(SettingsStore.shared.localized("The game list could not be sent."))
                NSLog("[ARMSX2 iOS DeepLink] library export callback invalid")
                return
            }

            UIApplication.shared.open(callbackURL, options: [:]) { didOpen in
                NSLog("[ARMSX2 iOS DeepLink] library export games=%ld callback open result=%ld", gameCount, didOpen ? 1 : 0)
                if !didOpen {
                    Task { @MainActor in
                        showMessage(SettingsStore.shared.localized("The game list could not be sent."))
                    }
                }
            }
        } catch {
            showMessage(SettingsStore.shared.localized("The game list could not be sent.") + "\n" + error.localizedDescription)
            NSLog("[ARMSX2 iOS DeepLink] library export failed: %@", error.localizedDescription)
        }
    }

    private static func libraryPayload() async -> [String: Any] {
        // An external drive can sleep, so its folders are never read on the main thread.
        let listed = await Task.detached(priority: .userInitiated) { listedGames() }.value
        let games: [[String: Any]] = listed
            .filter { !$0.name.lowercased().hasSuffix(".elf") }
            .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
            .map { game in
                let read = ARMSX2Bridge.gameMetadata(forISO: game.bootName)
                let libraryKey = ISOEntry.libraryKey(game.bootName, isExternal: game.bootName == game.path)
                let metadata = read[.crc] == nil ? GameLibrarySnapshot.shared.cachedMetadata(for: libraryKey) ?? read : read
                let title = metadata[.title] ?? metadata[.fileTitle] ?? URL(fileURLWithPath: game.name).deletingPathExtension().lastPathComponent
                let fileURL = URL(fileURLWithPath: game.path)

                return [
                    "title": title,
                    "fileName": game.name,
                    "serial": metadata[.serial] ?? "",
                    "region": metadata[.region] ?? "",
                    "crc": metadata[.crc] ?? "",
                    "fileSize": fileSize(at: fileURL),
                    "fileType": fileURL.pathExtension.uppercased(),
                    "launchURL": launchURL(forISO: game.name)
                ]
            }

        return [
            "schema": "com.armsx2.library.v1",
            "app": "ARMSX2 iOS",
            "version": ARMSX2Bridge.buildVersion(),
            "generatedAt": ISO8601DateFormatter().string(from: Date()),
            "gameCount": games.count,
            "games": games
        ]
    }

    private nonisolated static func listedGames() -> [(name: String, bootName: String, path: String, discs: [String])] {
        var seen = Set<String>()
        return ARMSX2Bridge.availableISOEntries().compactMap { entry in
            // First entry per name wins: the iso folder, then Documents, then external folders.
            guard let name = entry[.name] as? String, let path = entry[.path] as? String,
                  seen.insert(name).inserted else {
                return nil
            }
            let external = (entry[.external] as? NSNumber)?.boolValue == true
            return (name: name, bootName: external ? path : name, path: path, discs: entry[.discs] as? [String] ?? [])
        }
    }

    private static func fileSize(at url: URL) -> Int64 {
        guard let value = try? FileManager.default.attributesOfItem(atPath: url.path)[.size] as? NSNumber else {
            return 0
        }
        return value.int64Value
    }

    private static func launchGame(from url: URL) {
        guard let game = queryValue(["game", "iso", "file", "name"], in: url) else {
            showMessage(SettingsStore.shared.localized("The link does not say which game to start."))
            NSLog("[ARMSX2 iOS DeepLink] launch missing game url=%@", url.absoluteString)
            return
        }

        Task {
            let found = await Task.detached(priority: .userInitiated) { bootName(forListedName: game) }.value
            guard let bootName = found else {
                showMessage(SettingsStore.shared.localized(format: "%@ is not in your library.", game))
                NSLog("[ARMSX2 iOS DeepLink] launch missing game=%@", game)
                return
            }

            NSLog("[ARMSX2 iOS DeepLink] launching game=%@ boot=%@", game, bootName)
            GameSession.shared.bootGame(isoName: bootName)
        }
    }

    private nonisolated static func bootName(forListedName name: String) -> String? {
        let games = listedGames()
        // The link can be older than the playlist that lists its disc.
        return (games.first { $0.name == name } ?? games.first { $0.discs.contains { $0.hasSuffix("/" + name) } })?.bootName
    }

    private static func callbackURL(base: String, payload: String) -> URL? {
        let decodedBase = base.removingPercentEncoding ?? base
        let candidates = decodedBase == base ? [base] : [base, decodedBase]

        for candidate in candidates {
            guard var components = URLComponents(string: candidate) else {
                continue
            }

            var items = components.queryItems ?? []
            items.append(URLQueryItem(name: "source", value: "armsx2-ios"))
            items.append(URLQueryItem(name: "payload", value: payload))
            components.queryItems = items
            if let url = components.url {
                return url
            }
        }

        return nil
    }

    private static func base64URLEncoded(_ data: Data) -> String {
        data.base64EncodedString()
            .replacingOccurrences(of: "+", with: "-")
            .replacingOccurrences(of: "/", with: "_")
            .replacingOccurrences(of: "=", with: "")
    }

    private static func percentEncoded(_ value: String) -> String {
        var allowed = CharacterSet.urlQueryAllowed
        allowed.remove(charactersIn: "&=+")
        return value.addingPercentEncoding(withAllowedCharacters: allowed) ?? value
    }

    private static func showMessage(_ message: String) {
        FileImportHandler.shared.presentImportResult(message)
    }
}

@objc class DeepLinkBridge: NSObject {
    @objc static func handle(_ urls: [URL]) {
        Task { @MainActor in
            let files = urls.filter { !DiscordPresence.shared.handles($0) && !ARMSX2DeepLinkHandler.handle($0) }
            if !files.isEmpty { FileImportHandler.shared.openFiles(files) }
        }
    }

    /// Holding the app icon offers the game played last, as long as it is there.
    @MainActor @objc static func updateLastGameShortcut() {
        let game = SettingsStore._lastGameConfig.load()
        UIApplication.shared.shortcutItems = game.isEmpty || !ARMSX2Bridge.canResolveISO(game) ? [] : [
            UIApplicationShortcutItem(
                type: "last-game",
                localizedTitle: SettingsStore.shared.localized("Continue"),
                localizedSubtitle: GameDisplayNameStore.shared.displayName(for: game),
                icon: UIApplicationShortcutIcon(type: .play),
                userInfo: ["game": game as NSString]
            )
        ]
    }

    @MainActor @objc static func open(_ shortcut: UIApplicationShortcutItem) {
        guard let game = shortcut.userInfo?["game"] as? String else { return }
        let session = GameSession.shared
        if session.runningGameName != game {
            session.bootGame(isoName: game, continuesAtOnce: true)
        } else if AppState.shared.currentScreen == .menu {
            session.returnToGame()
        }
    }
}
