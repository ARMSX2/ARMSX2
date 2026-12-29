// ExternalGameLibrary.swift — Security-scoped external game folders for iOS
// SPDX-License-Identifier: GPL-3.0+

import Foundation

struct ExternalGameDirectory: Identifiable, Hashable {
    let id: String
    let displayName: String
    let path: String
    let isDirectory: Bool
}

@MainActor
@Observable
final class ExternalGameLibrary {
    static let shared = ExternalGameLibrary()
    static let didChangeNotification = Notification.Name("ARMSX2iOSExternalGameLibraryDidChange")

    private(set) var directories: [ExternalGameDirectory] = []
    private static let gameExtensions = Set(["iso", "chd", "img", "bin", "mdf", "cso", "zso", "gz", "elf"])

    private init() {
        reload()
    }

    func reload() {
        let records = UserDefaults.standard.array(forKey: ARMSX2iOSExternalGameDirectories) as? [[String: Any]] ?? []
        directories = records.compactMap { record in
            guard let id = record[ARMSX2GameLibraryKey.id.rawValue] as? String,
                  let displayName = record[ARMSX2GameLibraryKey.displayName.rawValue] as? String,
                  let path = record[ARMSX2GameLibraryKey.path.rawValue] as? String else {
                return nil
            }
            let isDirectory = (record[ARMSX2GameLibraryKey.isDirectory.rawValue] as? Bool) ?? ((record[ARMSX2GameLibraryKey.kind.rawValue] as? String) != "file")
            return ExternalGameDirectory(id: id, displayName: displayName, path: path, isDirectory: isDirectory)
        }
    }

    @discardableResult
        func addLocation(_ url: URL) -> String {
            let accessing = url.startAccessingSecurityScopedResource()
            defer {
                if accessing {
                    url.stopAccessingSecurityScopedResource()
                }
            }

            let standardizedURL = url.standardizedFileURL
            let resourceValues = try? standardizedURL.resourceValues(forKeys: [.isDirectoryKey])
            let isGameFile = Self.isSupportedGameFileURL(standardizedURL)
            let isDirectory = resourceValues?.isDirectory ?? !isGameFile
            let cloudProvider = Self.isLikelyCloudProvider(standardizedURL)
            let scanDisabled = isDirectory && cloudProvider
            guard isDirectory || isGameFile else {
                NSLog("[ARMSX2 iOS External Games] rejected unsupported location path=%@", standardizedURL.path)
                if FileImportHandler.packedExtensions.contains(standardizedURL.pathExtension.lowercased()) {
                    return SettingsStore.shared.localized(FileImportHandler.packedFileMessage)
                }
                return SettingsStore.shared.localized("This can't be added. Choose a folder or a PS2 game.")
            }
            if cloudProvider {
                NSLog("[ARMSX2 iOS External Games] rejected cloud provider direct access path=%@", standardizedURL.path)
                return SettingsStore.shared.localized("Games can't run from Google Drive, because the files are not always on your device. Copy the game into the app with Import Games.")
            }

        do {
            let bookmarkData = try standardizedURL.bookmarkData(
                options: [],
                includingResourceValuesForKeys: nil,
                relativeTo: nil
            )
            var records = UserDefaults.standard.array(forKey: ARMSX2iOSExternalGameDirectories) as? [[String: Any]] ?? []
            let path = standardizedURL.path
            let displayName = standardizedURL.lastPathComponent.isEmpty ? path : standardizedURL.lastPathComponent
            let record: [String: Any] = [
                ARMSX2GameLibraryKey.id.rawValue: UUID().uuidString,
                ARMSX2GameLibraryKey.displayName.rawValue: displayName,
                ARMSX2GameLibraryKey.path.rawValue: path,
                ARMSX2GameLibraryKey.bookmarkData.rawValue: bookmarkData,
                ARMSX2GameLibraryKey.isDirectory.rawValue: isDirectory,
                ARMSX2GameLibraryKey.kind.rawValue: isDirectory ? "folder" : "file",
                ARMSX2GameLibraryKey.scanDisabled.rawValue: scanDisabled,
            ]

            records.removeAll { existing in
                guard let existingPath = existing[ARMSX2GameLibraryKey.path.rawValue] as? String else { return false }
                return URL(fileURLWithPath: existingPath).standardizedFileURL.path == path
            }
            records.append(record)
            UserDefaults.standard.set(records, forKey: ARMSX2iOSExternalGameDirectories)
            reload()
            NotificationCenter.default.post(name: Self.didChangeNotification, object: nil)

            NSLog("[ARMSX2 iOS External Games] added %@ path=%@ securityScoped=%d scanDisabled=%d",
                  isDirectory ? "folder" : "file", path, accessing ? 1 : 0, scanDisabled ? 1 : 0)
            if scanDisabled {
                return SettingsStore.shared.localized(format: "Folder added: %@. A cloud folder can't be searched for games, so add the game file itself.", displayName)
            }
            return SettingsStore.shared.localized(format: isDirectory ? "Folder added: %@. Tap Refresh to look for games in it." : "Game added: %@", displayName)
        } catch {
            NSLog("[ARMSX2 iOS External Games] bookmark failed path=%@ error=%@", standardizedURL.path, error.localizedDescription)
            return SettingsStore.shared.localized("This could not be added.") + "\n" + error.localizedDescription
        }
    }

    func removeDirectory(id: String) {
        var records = UserDefaults.standard.array(forKey: ARMSX2iOSExternalGameDirectories) as? [[String: Any]] ?? []
        records.removeAll { ($0[ARMSX2GameLibraryKey.id.rawValue] as? String) == id }
        UserDefaults.standard.set(records, forKey: ARMSX2iOSExternalGameDirectories)
        reload()
        NotificationCenter.default.post(name: Self.didChangeNotification, object: nil)
    }

        static func isSupportedGameFileURL(_ url: URL) -> Bool {
            if hasSupportedGameExtension(url.path) || hasSupportedGameExtension(url.lastPathComponent) {
                return true
            }

            let values = try? url.resourceValues(forKeys: [.nameKey, .localizedNameKey])
            if let name = values?.name, hasSupportedGameExtension(name) {
                return true
            }
            if let localizedName = values?.localizedName, hasSupportedGameExtension(localizedName) {
                return true
            }

            return false
        }

        private static func hasSupportedGameExtension(_ name: String) -> Bool {
            let ext = (name as NSString).pathExtension.lowercased()
            return gameExtensions.contains(ext)
        }

        private static func isLikelyCloudProvider(_ url: URL) -> Bool {
            let path = url.path.lowercased()
            let name = url.lastPathComponent.lowercased()
            return path.contains("google") || name.contains("google")
        }
}
