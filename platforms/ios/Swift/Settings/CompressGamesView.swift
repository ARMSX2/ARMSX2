// CompressGamesView.swift — Settings › Storage › Compress Games: convert games to CHD to free space
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CompressGamesView: View {
    /// Set when opened from a game's menu: only that game is shown, and it starts on Compress.
    var focus: ISOEntry? = nil

    @State private var settings = SettingsStore.shared
    @State private var converter = ChdConverter.shared
    @State private var games: [ISOEntry] = []

    private enum Row: Identifiable {
        case job(ChdConverter.Job)
        case idle(ISOEntry)

        var id: String {
            switch self {
            case let .job(job): job.id
            case let .idle(game): ChdConverter.sourcePath(of: game) ?? game.id
            }
        }
    }

    private var idleGames: [ISOEntry] {
        games.filter { ChdConverter.canConvert($0) && converter.job(for: $0) == nil && isInFocus($0) }
    }

    private var rows: [Row] {
        let jobs = converter.jobs.filter { job in focus.map { ChdConverter.sourcePath(of: $0) == job.id } ?? true }
        return jobs.map(Row.job) + idleGames.map(Row.idle)
    }

    private func isInFocus(_ game: ISOEntry) -> Bool {
        guard let focus else { return true }
        return ChdConverter.sourcePath(of: game) == ChdConverter.sourcePath(of: focus)
    }

    private var singleFileGames: [ISOEntry] {
        games.filter { ChdConverter.sourcePath(of: $0) != nil && ChdConverter.isSingleExternalFile($0) }
    }

    private var possibleSaving: Int64 {
        idleGames.reduce(0) { total, game in
            guard let path = ChdConverter.sourcePath(of: game), let estimate = converter.estimates[path] else { return total }
            return total + max(0, Int64(game.size) - estimate)
        }
    }

    private var controllerTargetOrder: [String] {
        var order = ["settings.compress.compression"]
        if focus == nil, !idleGames.isEmpty { order.append("settings.compress.all") }
        for (index, row) in rows.enumerated() {
            order += targets(for: row).map { "settings.compress.\(index).\($0)" }
        }
        return order
    }

    var body: some View {
        SettingsForm(order: controllerTargetOrder) {
            SettingsGroup(
                note: "A CHD holds the same game in less space. Each one is read back and compared with the original before you are asked to delete it."
            ) {
                SettingsPicker(
                    "Compression",
                    id: "settings.compress.compression",
                    selection: $converter.compression,
                    options: [
                        (id: ARMSX2ChdCompression.fastLoading, title: "Fast Loading"),
                        (id: ARMSX2ChdCompression.smallest, title: "Smallest File"),
                    ],
                    line: converter.compression == .fastLoading
                        ? "Compresses and loads quickly; files are a little bigger."
                        : "About 4% smaller, but three times slower to compress and slower to load.",
                    info: "Fast Loading uses zstd and Smallest File uses LZMA. Both keep every byte of the game, so either one plays the same.",
                    default: .fastLoading
                )
                .disabled(converter.isWorking)

                if focus == nil, !idleGames.isEmpty {
                    SettingsButton(
                        "Compress All",
                        id: "settings.compress.all",
                        icon: "archivebox",
                        line: possibleSaving > 0
                            ? (idleGames.count == 1
                                ? String(format: settings.localized("1 game, about %@ less."), formatBytes(possibleSaving))
                                : String(format: settings.localized("%d games, about %@ less."), idleGames.count, formatBytes(possibleSaving)))
                            : nil,
                        info: "Compresses the games below one after another. You choose for each game whether to delete its original once its CHD is checked."
                    ) {
                        converter.start(idleGames)
                    }
                }
            }

            SettingsGroup("Games") {
                if let notice = converter.notice {
                    SettingsNote(notice, warning: true)
                }
                if rows.isEmpty {
                    ContentUnavailableView(
                        settings.localized("Nothing to Compress"),
                        systemImage: "archivebox",
                        description: Text(settings.localized("ISO, CSO, ZSO and GZ games can be compressed. Games that are CHD already are not listed."))
                    )
                    .frame(maxWidth: .infinity)
                }
                ForEach(Array(rows.enumerated()), id: \.element.id) { index, row in
                    rowView(row, index: index)
                }
            }

            if !singleFileGames.isEmpty {
                SettingsGroup {
                    SettingsNote("Games added one file at a time from Files cannot be compressed. Import them, or add their folder in Storage.")
                }
            }
        }
        .navigationTitle(settings.localized("Compress Games"))
        .onAppear(perform: reload)
        .onReceive(NotificationCenter.default.publisher(for: ChdConverter.didChangeLibraryNotification)) { _ in
            // The library reloads first; read it once it has.
            Task { @MainActor in
                try? await Task.sleep(for: .seconds(1))
                reload()
            }
        }
        .onChange(of: converter.compression) { _, _ in converter.loadEstimates(for: idleGames) }
    }

    private func reload() {
        games = GameLibrarySnapshot.shared.entries
        converter.loadEstimates(for: idleGames)
    }

    private func targets(for row: Row) -> [String] {
        switch row {
        case .idle:
            return ["start"]
        case let .job(job):
            switch job.status {
            case .queued, .working, .paused: return ["cancel"]
            case .finished: return ["delete", "keep"]
            case .failed: return ["retry"]
            case .deletedOriginal, .keptOriginal: return []
            }
        }
    }

    @ViewBuilder
    private func rowView(_ row: Row, index: Int) -> some View {
        switch row {
        case let .idle(game):
            let size = Int64(game.size)
            let estimate = ChdConverter.sourcePath(of: game).flatMap { converter.estimates[$0] }
            gameRow(
                title: game.displayName,
                detail: estimate.map {
                    String(format: settings.localized("%@ → about %@"), formatBytes(size), formatBytes($0))
                } ?? formatBytes(size)
            ) {
                rowButton("Compress", id: "settings.compress.\(index).start") {
                    converter.start([game])
                }
            }

        case let .job(job):
            jobRow(job, index: index)
        }
    }

    @ViewBuilder
    private func jobRow(_ job: ChdConverter.Job, index: Int) -> some View {
        let prefix = "settings.compress.\(index)"
        switch job.status {
        case .queued:
            gameRow(title: job.title, detail: settings.localized("Waiting")) {
                rowButton("Cancel", id: "\(prefix).cancel") { converter.cancel(job.id) }
            }
        case let .working(checking, fraction):
            let percent = String(
                format: settings.localized(checking ? "Checking %d%%" : "Compressing %d%%"),
                Int(fraction * 100)
            )
            gameRow(
                title: job.title,
                detail: converter.secondsLeft(job).flatMap(Self.timeLeft).map {
                    percent + " · " + String(format: settings.localized("about %@ left"), $0)
                } ?? percent,
                progress: fraction
            ) {
                rowButton("Cancel", id: "\(prefix).cancel") { converter.cancel(job.id) }
            }
        case let .paused(reason):
            gameRow(title: job.title, detail: reason) {
                rowButton("Cancel", id: "\(prefix).cancel") { converter.cancel(job.id) }
            }
        case let .finished(_, chdBytes):
            VStack(alignment: .leading, spacing: 8) {
                gameRow(
                    title: job.title,
                    detail: String(
                        format: settings.localized("Done and checked: %@ → %@. Delete the original?"),
                        formatBytes(job.sourceBytes), formatBytes(chdBytes)
                    )
                ) { EmptyView() }
                HStack(spacing: 12) {
                    rowButton("Delete Original", id: "\(prefix).delete", role: .destructive) {
                        converter.deleteOriginal(job.id)
                    }
                    rowButton("Keep Both", id: "\(prefix).keep") {
                        converter.keepOriginal(job.id)
                    }
                    Spacer(minLength: 0)
                }
            }
        case let .deletedOriginal(saved):
            gameRow(
                title: job.title,
                detail: String(format: settings.localized("Compressed. %@ freed."), formatBytes(saved)),
                symbol: "checkmark.circle.fill"
            ) { EmptyView() }
        case .keptOriginal:
            gameRow(title: job.title, detail: settings.localized("Compressed. The original was kept."),
                    symbol: "checkmark.circle") { EmptyView() }
        case let .failed(message):
            gameRow(title: job.title, detail: message, symbol: "exclamationmark.triangle.fill") {
                rowButton("Try Again", id: "\(prefix).retry") {
                    if let game = GameLibrarySnapshot.shared.entries.first(where: { ChdConverter.sourcePath(of: $0) == job.id }) {
                        converter.start([game])
                    }
                }
            }
        }
    }

    private func gameRow<Trailing: View>(
        title: String,
        detail: String,
        progress: Double? = nil,
        symbol: String? = nil,
        @ViewBuilder trailing: () -> Trailing
    ) -> some View {
        HStack(alignment: .center, spacing: 12) {
            VStack(alignment: .leading, spacing: 4) {
                HStack(spacing: 6) {
                    if let symbol {
                        Image(systemName: symbol).foregroundStyle(.secondary)
                    }
                    Text(title)
                        .font(.body.weight(.medium))
                        .lineLimit(2)
                }
                Text(detail)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                if let progress {
                    ProgressView(value: progress)
                }
            }
            .accessibilityElement(children: .combine)
#if ARMSX2_PS2_MODE
            .ps2Line(title, detail)
#endif
            Spacer(minLength: 0)
            trailing()
        }
        .padding(.vertical, 4)
    }

    private func rowButton(
        _ title: String,
        id: String,
        role: ButtonRole? = nil,
        action: @escaping () -> Void
    ) -> some View {
        Button(settings.localized(title), role: role, action: action)
            .buttonStyle(.bordered)
            .controllerAccessibilityActionTarget(id: id, label: settings.localized(title), action: action)
    }

    /// Counted like the library's sizes, so a game shows the same size in both.
    private func formatBytes(_ bytes: Int64) -> String {
        ByteCountFormatter.string(fromByteCount: bytes, countStyle: .memory)
    }

    private static func timeLeft(_ seconds: TimeInterval) -> String? {
        let formatter = DateComponentsFormatter()
        formatter.unitsStyle = .short
        formatter.allowedUnits = seconds < 60 ? [.second] : [.hour, .minute]
        formatter.maximumUnitCount = 2
        return formatter.string(from: seconds < 60 ? seconds : (seconds / 60).rounded(.up) * 60)
    }
}
