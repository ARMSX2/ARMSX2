// PatchStore+Download.swift — patch database download
// SPDX-License-Identifier: GPL-3.0+

import Foundation

extension PatchStore {
    // MARK: - Database download

    func downloadFromDatabase(forISO iso: String, asCheat: Bool) async {
        await queryDatabase(forISO: iso, asCheat: asCheat) { text, source in
            writePatch(text: text, forISO: iso, asCheat: asCheat, autoEnable: false, source: .database, sourceDetail: source)
        } finish: { sources in
            // Refresh so newly installed entries show up without reopening the manager.
            loadInstalled(forISO: iso, launchContext: launchContext)
            let list = sources.joined(separator: ", ")
            applyFeedback(Self.text(asCheat ? "Cheat downloaded from %@. Enable the entries you want." : "Patch downloaded from %@. Enable the entries you want.", list), kind: .success, beside: asCheat)
        }
    }

    func findOffers(forISO iso: String, asCheat: Bool) async {
        var found: [PatchOffer] = []
        await queryDatabase(forISO: iso, asCheat: asCheat) { text, source in
            found += PnachParser.offers(text, source: source, isCheat: asCheat)
            return .success
        } finish: { _ in
            var seen = Set<String>()
            offers = found.filter { seen.insert($0.id).inserted }
            if offers.isEmpty {
                applyFeedback(Self.text("The database has no separate entries for this game. Download the whole file instead."), kind: .information, beside: asCheat)
            }
        }
    }

    /// Adds one entry to the game's file and switches it on.
    func install(_ offer: PatchOffer) {
        let outcome = writePatch(text: offer.text, forISO: isoName, asCheat: offer.isCheat, autoEnable: true,
                                 source: .database, sourceDetail: offer.source)
        guard outcome.isSuccess else { return applyFeedback(outcome.message, kind: .error, beside: offer.isCheat) }
        loadInstalled(forISO: isoName, launchContext: launchContext)
        let settings = SettingsStore.shared
        let isOn = installed.contains { offer.matches($0) && $0.enabled }
        applyFeedback(String(format: settings.localized(isOn ? "%@ is on. Some changes apply after you restart the game." : "%@ was added. Hardcore Mode keeps it off."), offer.name),
                      kind: .success, beside: offer.isCheat)
    }

    /// Calls `use` for every database that has a file for this game, then `finish` with the ones it worked for.
    private func queryDatabase(forISO iso: String, asCheat: Bool, use: (_ text: String, _ source: String) -> InstallOutcome,
                               finish: (_ sources: [String]) -> Void) async {
        let requestGeneration = presentationGeneration
        let crc = iso == isoName ? currentCRC : Self.formattedCRC(ARMSX2Bridge.gameSettings(forISO: iso)[.crc] as? String)
        guard !crc.isEmpty else {
            applyFeedback(Self.text(identityState.guidance ?? "Database matching is unavailable for this game."), kind: .information, beside: asCheat)
            return
        }

        let templates = (asCheat ? cheatDatabaseURLTemplates : patchDatabaseURLTemplates)
            .filter { Self.isConfiguredDatabaseTemplate($0) }
        guard !templates.isEmpty else {
            applyFeedback(Self.text(asCheat
                ? "No cheat database source is configured. Add a trusted URL in Advanced."
                : "No patch database source is configured. Add a trusted URL in Advanced."), kind: .information, beside: asCheat)
            return
        }

        let serial = iso == isoName ? currentSerial : PadLayoutGameIdentity.normalizedSerial(ARMSX2Bridge.gameSettings(forISO: iso)[.serial] as? String)
        let title = iso == isoName ? currentTitle : (ARMSX2Bridge.gameMetadata(forISO: iso)[.title] ?? iso)

        isDownloading = true
        defer {
            if requestGeneration == presentationGeneration {
                isDownloading = false
            }
        }

        var succeededSources: [String] = []
        var notFoundCount = 0
        var firstError: String?

        for template in templates {
            guard !Task.isCancelled, requestGeneration == presentationGeneration else { return }
            guard let url = resolvedDatabaseURL(template: template, serial: serial, crc: crc, title: title) else {
                continue
            }
            let sourceName = PatchSource.databaseName(forTemplate: template)

            do {
                var request = URLRequest(url: url)
                request.timeoutInterval = 10
                request.cachePolicy = .reloadIgnoringLocalCacheData
                let (data, response) = try await URLSession.shared.data(for: request)
                guard !Task.isCancelled, requestGeneration == presentationGeneration else { return }
                guard let http = response as? HTTPURLResponse else {
                    if firstError == nil { firstError = Self.text("Could not download from %@.", sourceName) }
                    continue
                }
                if http.statusCode == 404 {
                    notFoundCount += 1
                    continue
                }
                guard http.statusCode == 200 else {
                    if firstError == nil { firstError = Self.text("%@ returned status %d.", sourceName, http.statusCode) }
                    continue
                }
                guard data.count <= Self.maxPatchDownloadBytes else {
                    if firstError == nil { firstError = Self.text("The file from %@ is too large to be a valid patch.", sourceName) }
                    continue
                }
                guard let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .ascii) else {
                    if firstError == nil { firstError = Self.text("The file from %@ was not a valid patch.", sourceName) }
                    continue
                }
                guard case .valid = PnachParser.parse(text) else {
                    if firstError == nil { firstError = Self.text("The file from %@ was not a valid patch.", sourceName) }
                    continue
                }
                guard !Task.isCancelled, requestGeneration == presentationGeneration else { return }
                let outcome = use(text, sourceName)
                if outcome.isSuccess {
                    succeededSources.append(sourceName)
                } else {
                    if firstError == nil { firstError = "\(sourceName): \(outcome.message)" }
                }
            } catch {
                guard !Task.isCancelled, requestGeneration == presentationGeneration else { return }
                if firstError == nil { firstError = Self.text("Could not reach %@. Check your connection or URL.", sourceName) }
            }
        }

        guard !Task.isCancelled, requestGeneration == presentationGeneration else { return }

        if !succeededSources.isEmpty {
            finish(succeededSources)
        } else if notFoundCount == templates.count {
            applyFeedback(
                Self.text(asCheat
                    ? "No cheat found in any configured database."
                    : "No patch found in any configured database."),
                kind: .information, beside: asCheat
            )
        } else if let firstError {
            applyFeedback(firstError, kind: .error, beside: asCheat)
        } else {
            applyFeedback(Self.text("Could not download from any configured database."), kind: .error, beside: asCheat)
        }
    }

    private func resolvedDatabaseURL(template: String, serial: String, crc: String, title: String) -> URL? {
        guard Self.isConfiguredDatabaseTemplate(template) else { return nil }
        if template.contains("${serial}") && serial.isEmpty { return nil }
        if template.contains("${crc}") && crc.isEmpty { return nil }
        if template.contains("${title}") && title.isEmpty { return nil }

        let filled = template
            .replacingOccurrences(of: "${serial}", with: urlComponent(serial))
            .replacingOccurrences(of: "${crc}", with: urlComponent(crc))
            .replacingOccurrences(of: "${title}", with: urlComponent(title))
        guard !filled.contains("${") else { return nil }
        guard let url = URL(string: filled) else { return nil }
        // Defense-in-depth: even with percent-encoded substitutions, only allow a real
        // http(s) URL whose host is not a loopback/link-local target.
        return Self.isSafeDownloadURL(url) ? url : nil
    }

    private func urlComponent(_ value: String) -> String {
        var allowed = CharacterSet.urlPathAllowed
        allowed.remove(charactersIn: "/")
        return value.addingPercentEncoding(withAllowedCharacters: allowed) ?? value
    }

    // http is permitted alongside https so existing users who configured a plain-http
    // source keep working; https remains the default and the recommendation.
    static func isConfiguredDatabaseTemplate(_ template: String) -> Bool {
        template.hasPrefix("http://") || template.hasPrefix("https://")
    }

    /// Caps downloaded patch files so a misconfigured or hostile source cannot push an
    /// arbitrarily large payload through the single-template download path.
    private static let maxPatchDownloadBytes = 2_000_000

    /// Validates a resolved download URL for the current single-template surface: only
    /// http/https with a real, non-loopback host. Broader private-range blocking and
    /// redirect policing belong with the multi-source repository work.
    private static func isSafeDownloadURL(_ url: URL) -> Bool {
        guard let scheme = url.scheme?.lowercased(),
              scheme == "http" || scheme == "https" else { return false }
        guard let host = url.host, !host.isEmpty else { return false }
        return !isDisallowedHost(host)
    }

    private static func isDisallowedHost(_ host: String) -> Bool {
        let lower = host.lowercased()
        let candidate = lower.hasPrefix("[") && lower.hasSuffix("]")
            ? String(lower.dropFirst().dropLast())
            : lower
        if candidate == "localhost" { return true }
        // IPv4 loopback (127.0.0.0/8) and link-local (169.254.0.0/16).
        if candidate.hasPrefix("127.") { return true }
        if candidate.hasPrefix("169.254.") { return true }
        // IPv6 loopback.
        if candidate == "::1" { return true }
        return false
    }

    static func formattedCRC(_ value: String?) -> String {
        let normalized = PadLayoutGameIdentity.normalizedCRC(value)
        guard let crc = UInt32(normalized, radix: 16), crc != 0 else { return "" }
        return String(format: "%08X", crc)
    }
}
