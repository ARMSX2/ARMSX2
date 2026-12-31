// RetroAchievementsLeaderboardsView.swift — the running game's leaderboards, top scores and the player's rank
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

enum RetroLeaderboardRoute: Hashable {
    case list
    case board(RetroLeaderboard)
}

struct RetroLeaderboard: Identifiable, Hashable {
    let id: Int
    let title: String
    let description: String
    let subsetId: Int

    init(dictionary: [ARMSX2RAStateKey: Any]) {
        id = (dictionary[.id] as? NSNumber)?.intValue ?? 0
        title = dictionary[.title] as? String ?? ""
        description = dictionary[.description] as? String ?? ""
        subsetId = (dictionary[.subsetId] as? NSNumber)?.intValue ?? 0
    }
}

struct RetroLeaderboardEntry: Identifiable, Equatable {
    let rank: Int
    let user: String
    let score: String
    let isSelf: Bool
    var id: String { "\(rank)-\(user)" }

    init(dictionary: [ARMSX2RAStateKey: Any]) {
        rank = (dictionary[.rank] as? NSNumber)?.intValue ?? 0
        user = dictionary[.user] as? String ?? ""
        score = dictionary[.score] as? String ?? ""
        isSelf = (dictionary[.isSelf] as? NSNumber)?.boolValue ?? false
    }
}

struct RetroLeaderboardPage {
    var top: [RetroLeaderboardEntry] = []
    var nearby: [RetroLeaderboardEntry] = []
    var total = 0
    var fetchedAt = Date.distantPast
}

// Results stay for five minutes, so moving between boards does not hit RetroAchievements every time.
@MainActor
enum RetroLeaderboardCache {
    static var pages: [Int: RetroLeaderboardPage] = [:]
    static let lifetime: TimeInterval = 300
}

struct RetroAchievementsLeaderboardsView: View {
    let settings: SettingsStore
    let leaderboards: [RetroLeaderboard]
    let onOpen: (RetroLeaderboard) -> Void

    var body: some View {
        List {
            if leaderboards.isEmpty {
                Text(settings.localized("This game has no leaderboards."))
                    .panelSmallPrint()
            }
            ForEach(leaderboards) { board in
                NavigationLink(value: RetroLeaderboardRoute.board(board)) {
                    VStack(alignment: .leading, spacing: 3) {
                        Text(board.title)
                            .font(.subheadline.weight(.semibold))
                        if !board.description.isEmpty {
                            Text(board.description)
                                .font(.caption)
                                .panelSmallPrint()
                                .lineLimit(2)
                        }
                    }
                    .padding(.vertical, 2)
                }
                .controllerAccessibilityActionTarget(
                    id: "runtime.retro-achievements.board.\(board.id)",
                    label: board.title
                ) {
                    onOpen(board)
                }
            }
        }
        .navigationTitle(settings.localized("Leaderboards"))
        .navigationBarTitleDisplayMode(.inline)
    }
}

struct RetroLeaderboardDetailView: View {
    let settings: SettingsStore
    let board: RetroLeaderboard

    @Environment(\.panelSmallPrintStyle) private var smallPrintStyle
    @State private var page = RetroLeaderboardPage()
    @State private var loading = false
    @State private var error: String?

    private static let topCount = 50
    private static let nearbyCount = 10

    var body: some View {
        List {
            if !board.description.isEmpty {
                Section {
                    Text(board.description)
                        .font(.caption)
                        .panelSmallPrint()
                }
            }
            if let error {
                Section {
                    Label(error, systemImage: "exclamationmark.triangle.fill")
                        .foregroundStyle(.orange)
                    Button(settings.localized("Try Again")) { load(force: true) }
                }
            }
            if page.nearby.contains(where: \.isSelf) {
                Section(settings.localized("Your Rank")) {
                    ForEach(page.nearby) { row($0, section: "near") }
                }
            }
            if !page.top.isEmpty {
                Section(String(format: settings.localized("Top %d of %d"), page.top.count, page.total)) {
                    ForEach(page.top) { row($0, section: "top") }
                }
            } else if !loading && error == nil {
                Text(settings.localized("Nobody has a score here yet."))
                    .panelSmallPrint()
            }
        }
        .overlay {
            if loading && page.top.isEmpty {
                ProgressView()
            }
        }
        .navigationTitle(board.title)
        .navigationBarTitleDisplayMode(.inline)
        .refreshable { load(force: true) }
        .onAppear { load(force: false) }
    }

    private func row(_ entry: RetroLeaderboardEntry, section: String) -> some View {
        HStack(spacing: 12) {
            Text("#\(entry.rank)")
                .font(.subheadline.monospacedDigit().weight(.semibold))
                .foregroundStyle(entry.rank <= 3 ? AnyShapeStyle(.yellow) : smallPrintStyle)
                .frame(minWidth: 44, alignment: .leading)
            Text(entry.user)
                .font(.subheadline.weight(entry.isSelf ? .bold : .regular))
                .lineLimit(1)
            Spacer(minLength: 8)
            Text(entry.score)
                .font(.subheadline.monospacedDigit())
        }
        .listRowBackground(entry.isSelf ? Color.yellow.opacity(0.14) : nil)
        .accessibilityElement(children: .combine)
        .controllerAccessibilityActionTarget(
            id: "runtime.retro-achievements.rank.\(section).\(entry.id)",
            label: "\(entry.rank) \(entry.user)",
            activationFeedback: .silent
        ) {}
    }

    private func load(force: Bool) {
        if !force, let cached = RetroLeaderboardCache.pages[board.id],
           Date().timeIntervalSince(cached.fetchedAt) < RetroLeaderboardCache.lifetime {
            page = cached
            return
        }
        guard !loading else { return }
        loading = true
        error = nil
        let id = board.id
        ARMSX2Bridge.fetchRetroAchievementsLeaderboard(id: id, first: 1, count: Self.topCount) { top, total, topError in
            ARMSX2Bridge.fetchRetroAchievementsLeaderboard(id: id, first: 0, count: Self.nearbyCount) { nearby, _, _ in
                loading = false
                if let topError {
                    error = topError
                    return
                }
                let next = RetroLeaderboardPage(
                    top: top.map(RetroLeaderboardEntry.init),
                    nearby: nearby.map(RetroLeaderboardEntry.init),
                    total: total,
                    fetchedAt: Date()
                )
                RetroLeaderboardCache.pages[id] = next
                page = next
            }
        }
    }
}
