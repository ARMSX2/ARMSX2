// RetroAchievementsGamePanel.swift — the in-game RetroAchievements list and its rows
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

private struct RetroAchievementEntry: Identifiable, Equatable {
    let id: Int
    let title: String
    let description: String
    let badgePath: String?
    let measuredProgress: String
    let points: Int
    let state: Int
    let category: Int
    let bucket: Int
    let measuredPercent: Double
    let subsetId: Int
    let type: Int
    let unlockDate: Date?
    let rarity: Double
    let rarityHardcore: Double

    init?(dictionary: [ARMSX2RAStateKey: Any]) {
        guard let idNumber = dictionary[.id] as? NSNumber else { return nil }
        id = idNumber.intValue
        title = dictionary[.title] as? String ?? ""
        description = dictionary[.description] as? String ?? ""
        let rawBadgePath = (dictionary[.badgePath] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        badgePath = rawBadgePath.isEmpty ? nil : rawBadgePath
        measuredProgress = dictionary[.measuredProgress] as? String ?? ""
        points = (dictionary[.points] as? NSNumber)?.intValue ?? 0
        state = (dictionary[.state] as? NSNumber)?.intValue ?? 0
        category = (dictionary[.category] as? NSNumber)?.intValue ?? 0
        bucket = (dictionary[.bucket] as? NSNumber)?.intValue ?? 0
        measuredPercent = (dictionary[.measuredPercent] as? NSNumber)?.doubleValue ?? 0
        subsetId = (dictionary[.subsetId] as? NSNumber)?.intValue ?? 0
        type = (dictionary[.achievementType] as? NSNumber)?.intValue ?? 0
        let unlockTime = (dictionary[.unlockTime] as? NSNumber)?.doubleValue ?? 0
        unlockDate = unlockTime > 0 ? Date(timeIntervalSince1970: unlockTime) : nil
        rarity = (dictionary[.rarity] as? NSNumber)?.doubleValue ?? 100
        rarityHardcore = (dictionary[.rarityHardcore] as? NSNumber)?.doubleValue ?? 100
    }

    var isUnlocked: Bool { state == 2 }
    var isUnsupported: Bool { state == 3 || bucket == 3 }
    var isUnofficial: Bool { (category & 2) != 0 || bucket == 4 }
    var isActiveChallenge: Bool { bucket == 6 || bucket == 7 }
    var isMissable: Bool { type == 1 }

    // RC_CLIENT_ACHIEVEMENT_TYPE: 1 missable, 2 progression, 3 win.
    var typeBadge: (title: String, color: Color)? {
        switch type {
        case 1: return ("Missable", .orange)
        case 2: return ("Progression", .blue)
        case 3: return ("Win Condition", .green)
        default: return nil
        }
    }
}

private struct RetroAchievementSet: Identifiable, Equatable {
    let id: Int
    let title: String
    let unlocked: Int
    let total: Int
    let unlockedPoints: Int
    let totalPoints: Int

    init(dictionary: [ARMSX2RAStateKey: Any]) {
        func int(_ key: ARMSX2RAStateKey) -> Int { (dictionary[key] as? NSNumber)?.intValue ?? 0 }
        id = int(.id)
        title = dictionary[.title] as? String ?? ""
        unlocked = int(.unlockedAchievements)
        total = int(.totalAchievements)
        unlockedPoints = int(.unlockedPoints)
        totalPoints = int(.totalPoints)
    }
}

private enum RetroAchievementFilter: String, CaseIterable, Identifiable {
    case all = "All", locked = "Locked", unlocked = "Unlocked", missable = "Missable"
    var id: Self { self }

    func includes(_ entry: RetroAchievementEntry) -> Bool {
        switch self {
        case .all: return true
        case .locked: return !entry.isUnlocked
        case .unlocked: return entry.isUnlocked
        case .missable: return entry.isMissable && !entry.isUnlocked
        }
    }
}

struct RetroAchievementsGamePanel: View {
    @Environment(\.menuControllerInputRouter) private var controllerInput
    let settings: SettingsStore
    let onClose: () -> Void
    var onRestartForHardcore: (() -> Void)? = nil

    @State private var entries: [RetroAchievementEntry] = []
    @State private var state: [ARMSX2RAStateKey: Any] = [:]
    @State private var sets: [RetroAchievementSet] = []
    @State private var selectedSetId = 0
    @State private var filter = RetroAchievementFilter.all
    @State private var leaderboards: [RetroLeaderboard] = []
    @State private var path: [RetroLeaderboardRoute] = []
    @State private var showingLogin = false

    var body: some View {
        NavigationStack(path: $path) {
            List {
                if !loggedOut { summarySection }

                if loggedOut || entries.isEmpty {
                    emptySection
                } else {
                    filterSection
                    if visibleEntries.isEmpty {
                        Section {
                            Text(settings.localized("No achievements match this filter."))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    ForEach(groupedEntries, id: \.title) { group in
                        if !group.entries.isEmpty {
                            Section(group.title) {
                                ForEach(group.entries) { entry in
                                    RetroAchievementRow(entry: entry, settings: settings, hardcore: hardcoreActive)
                                        .controllerAccessibilityActionTarget(
                                            id: "runtime.retro-achievements.\(entry.id)",
                                            label: entry.title,
                                            activationFeedback: .silent
                                        ) {}
                                }
                            }
                        }
                    }
                }
            }
            // Hosted beside the fold, the panel's glass shows through as it does in Cheats.
            .scrollContentBackground(.hidden)
            .navigationTitle(settings.localized("RetroAchievements"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button(settings.localized("Done")) {
                        close()
                    }
                }
            }
            .navigationDestination(for: RetroLeaderboardRoute.self) { route in
                switch route {
                case .list:
                    RetroAchievementsLeaderboardsView(settings: settings, leaderboards: leaderboards) {
                        path.append(.board($0))
                    }
                case .board(let board):
                    RetroLeaderboardDetailView(settings: settings, board: board)
                }
            }
            .onAppear(perform: refresh)
            .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsStateChanged)) { _ in
                refresh()
            }
            .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievements)) { _ in
                refresh()
            }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "runtime.retro-achievements",
            priority: 345,
            onBack: {
                if path.isEmpty { close() } else { path.removeLast() }
                return true
            },
            usesExplicitTargetGeometryOnly: true
        )
        .sheet(isPresented: $showingLogin) {
            RetroAchievementsLoginSheet(username: state[.username] as? String ?? "", controllerInput: controllerInput) {
                showingLogin = false
                refresh()
            }
        }
    }

    private var filterSection: some View {
        Section {
            if sets.count > 1 {
                Picker(settings.localized("Set"), selection: $selectedSetId) {
                    ForEach(sets) { set in
                        Text("\(set.title) · \(set.unlocked)/\(set.total)").tag(set.id)
                    }
                }
                .pickerStyle(.menu)
                .controllerAccessibilityAdjustableTarget(
                    id: "runtime.retro-achievements.set",
                    label: settings.localized("Set"),
                    value: selectedSet?.title,
                    onActivate: { stepSet(1, wraps: true) },
                    onIncrement: { stepSet(1, wraps: false) },
                    onDecrement: { stepSet(-1, wraps: false) }
                )
            }
            Picker(settings.localized("Show"), selection: $filter) {
                ForEach(RetroAchievementFilter.allCases) { option in
                    Text(settings.localized(option.rawValue)).tag(option)
                }
            }
            .pickerStyle(.segmented)
            .controllerAccessibilityAdjustableTarget(
                id: "runtime.retro-achievements.filter",
                label: settings.localized("Show"),
                value: settings.localized(filter.rawValue),
                onActivate: { stepFilter(1, wraps: true) },
                onIncrement: { stepFilter(1, wraps: false) },
                onDecrement: { stepFilter(-1, wraps: false) }
            )
        }
    }

    private func stepFilter(_ delta: Int, wraps: Bool) {
        let all = RetroAchievementFilter.allCases
        let index = (all.firstIndex(of: filter) ?? 0) + delta
        filter = all[wraps ? (index + all.count) % all.count : min(max(index, 0), all.count - 1)]
    }

    private func stepSet(_ delta: Int, wraps: Bool) {
        guard !sets.isEmpty else { return }
        let index = (sets.firstIndex { $0.id == selectedSet?.id } ?? 0) + delta
        selectedSetId = sets[wraps ? (index + sets.count) % sets.count : min(max(index, 0), sets.count - 1)].id
    }

    private func turnOn() {
        ARMSX2Bridge.setRetroAchievementsEnabled(true)
    }

    private func openLogin() {
        RetroAchievementsLoginSheet.startAtField(username: state[.username] as? String ?? "", controllerInput: controllerInput)
        showingLogin = true
    }

    private func close() {
        onClose()
    }

    private var summarySection: some View {
        Section {
            VStack(alignment: .leading, spacing: 10) {
                HStack(spacing: 12) {
                    gameBadge

                    VStack(alignment: .leading, spacing: 4) {
                        Text(gameTitle)
                            .font(.headline)
                            .lineLimit(2)
                        if hardcoreActive {
                            Label(settings.localized("Hardcore"), systemImage: "flame.fill")
                                .font(.caption2.weight(.bold))
                                .foregroundStyle(.red)
                        }
                        Text(progressText)
                            .font(.subheadline.monospacedDigit())
                            .foregroundStyle(.secondary)
                    }
                }

                ProgressView(value: progressFraction)
                    .tint(.yellow)

                if !richPresence.isEmpty {
                    Label(richPresence, systemImage: "quote.bubble")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.vertical, 4)

            if hardcorePending, let onRestartForHardcore {
                Button(action: onRestartForHardcore) {
                    Label(settings.localized("Restart to Turn On Hardcore"), systemImage: "arrow.counterclockwise")
                }
                .controllerAccessibilityActionTarget(
                    id: "runtime.retro-achievements.hardcore-restart",
                    label: settings.localized("Restart to Turn On Hardcore"),
                    action: onRestartForHardcore
                )
            }

            if !leaderboards.isEmpty {
                Button {
                    path = [.list]
                } label: {
                    LabeledContent {
                        Text("\(leaderboards.count)")
                    } label: {
                        Label(settings.localized("Leaderboards"), systemImage: "list.number")
                    }
                }
                .controllerAccessibilityActionTarget(
                    id: "runtime.retro-achievements.leaderboards",
                    label: settings.localized("Leaderboards")
                ) {
                    path = [.list]
                }
            }
        }
    }

    @ViewBuilder
    private var emptySection: some View {
        Section {
            VStack(spacing: 10) {
                Image(systemName: "trophy")
                    .font(.largeTitle)
                    .foregroundStyle(.secondary)
                Text(emptyTitle)
                    .font(.headline)
                    .multilineTextAlignment(.center)
                if loggedOut {
                    let title = settings.localized(turnedOff ? "Enable RetroAchievements" : "Log In")
                    let action = turnedOff ? turnOn : openLogin
                    Button(title, action: action)
                        .onAccentText()
                        .buttonStyle(.borderedProminent)
                        .controllerAccessibilityActionTarget(id: "runtime.retro-achievements.login", label: title, action: action)
                } else {
                    Text(settings.localized("Start a supported game with RetroAchievements enabled, then reopen this panel."))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .multilineTextAlignment(.center)
                }
            }
            .frame(maxWidth: .infinity)
            .padding(28)
        }
    }

    @ViewBuilder
    private var gameBadge: some View {
        if let path = state[.gameIconPath] as? String,
           !path.isEmpty,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 54, height: 54)
                .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        } else {
            Image(systemName: "trophy.fill")
                .font(.system(size: 26, weight: .semibold))
                .foregroundStyle(.yellow)
                .frame(width: 54, height: 54)
                .background(.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 10, style: .continuous))
        }
    }

    private var gameTitle: String {
        let title = state[.gameTitle] as? String ?? ""
        return title.isEmpty ? settings.localized("Current Game") : title
    }

    private var richPresence: String {
        state[.richPresence] as? String ?? ""
    }

    private var hardcoreActive: Bool {
        (state[.hardcoreActive] as? NSNumber)?.boolValue ?? false
    }

    // Hardcore is switched on but waits for a clean boot, as RetroAchievements requires.
    private var hardcorePending: Bool {
        (state[.hardcorePreference] as? NSNumber)?.boolValue == true && !hardcoreActive
            && (state[.hasActiveGame] as? NSNumber)?.boolValue == true
    }

    // Bonus sets: the header counts the set on screen, not only the main one.
    private var selectedSet: RetroAchievementSet? {
        guard sets.count > 1 else { return nil }
        return sets.first { $0.id == selectedSetId } ?? sets.first
    }

    private var unlockedCount: Int {
        selectedSet?.unlocked ?? (state[.unlockedAchievements] as? NSNumber)?.intValue ?? entries.filter(\.isUnlocked).count
    }

    private var totalCount: Int {
        selectedSet?.total ?? (state[.totalAchievements] as? NSNumber)?.intValue ?? entries.filter { !$0.isUnofficial }.count
    }

    private var unlockedPoints: Int {
        selectedSet?.unlockedPoints ?? (state[.unlockedPoints] as? NSNumber)?.intValue
            ?? entries.filter(\.isUnlocked).reduce(0) { $0 + $1.points }
    }

    private var totalPoints: Int {
        selectedSet?.totalPoints ?? (state[.totalPoints] as? NSNumber)?.intValue
            ?? entries.filter { !$0.isUnofficial }.reduce(0) { $0 + $1.points }
    }

    private var visibleEntries: [RetroAchievementEntry] {
        entries.filter { entry in
            (selectedSet.map { entry.subsetId == $0.id } ?? true) && filter.includes(entry)
        }
    }

    private var progressFraction: Double {
        guard totalCount > 0 else { return 0 }
        return min(1, max(0, Double(unlockedCount) / Double(totalCount)))
    }

    private var progressText: String {
        "\(unlockedCount)/\(totalCount) \(settings.localized("achievements")) · \(unlockedPoints)/\(totalPoints) \(settings.localized("points"))"
    }

    private var emptyTitle: String {
        if turnedOff { return settings.localized("RetroAchievements is off.") }
        if loggedOut { return settings.localized("Log in to see your progress") }
        if (state[.hasActiveGame] as? NSNumber)?.boolValue == false {
            return settings.localized("No RetroAchievements game is active.")
        }
        return settings.localized("No achievements found for this game.")
    }

    /// Logging in again isn't needed for an account that is still there.
    private var turnedOff: Bool {
        (state[.enabled] as? NSNumber)?.boolValue == false && (state[.savedLogin] as? NSNumber)?.boolValue == true
    }

    private var loggedOut: Bool {
        (state[.loggedIn] as? NSNumber)?.boolValue == false && (state[.loginPending] as? NSNumber)?.boolValue != true
    }

    private var groupedEntries: [(title: String, entries: [RetroAchievementEntry])] {
        let entries = visibleEntries
        let active = entries.filter { $0.isActiveChallenge && !$0.isUnlocked && !$0.isUnsupported && !$0.isUnofficial }
        let locked = entries.filter { !$0.isUnlocked && !$0.isActiveChallenge && !$0.isUnsupported && !$0.isUnofficial }
        let unlocked = entries.filter { $0.isUnlocked && !$0.isUnofficial }
        let unofficial = entries.filter(\.isUnofficial)
        let unsupported = entries.filter(\.isUnsupported)

        return [
            (settings.localized("Active / Almost There"), active),
            (settings.localized("Locked"), locked),
            (settings.localized("Unlocked"), unlocked),
            (settings.localized("Unofficial"), unofficial),
            (settings.localized("Unsupported"), unsupported),
        ]
    }

    private func refresh() {
        state = ARMSX2Bridge.retroAchievementsState()
        entries = ARMSX2Bridge.retroAchievementsForCurrentGame()
            .compactMap { RetroAchievementEntry(dictionary: $0) }
        sets = ARMSX2Bridge.retroAchievementsSubsets().map(RetroAchievementSet.init)
        if !sets.contains(where: { $0.id == selectedSetId }), let first = sets.first {
            selectedSetId = first.id
        }
        leaderboards = ARMSX2Bridge.retroAchievementsLeaderboards().map(RetroLeaderboard.init)
    }
}

private struct RetroAchievementRow: View {
    let entry: RetroAchievementEntry
    let settings: SettingsStore
    let hardcore: Bool

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            badge

            VStack(alignment: .leading, spacing: 5) {
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    Text(entry.title.isEmpty ? settings.localized("Untitled Achievement") : entry.title)
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(entry.isUnlocked ? .primary : .secondary)
                        .lineLimit(2)
                    Spacer(minLength: 8)
                    Text("\(entry.points) pts")
                        .font(.caption.monospacedDigit().weight(.semibold))
                        .foregroundStyle(.yellow)
                }

                if !entry.description.isEmpty {
                    Text(entry.description)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(3)
                }

                HStack(spacing: 8) {
                    Label(statusText, systemImage: statusIcon)
                        .font(.caption2.weight(.semibold))
                        .foregroundStyle(statusColor)

                    if !entry.measuredProgress.isEmpty {
                        Text(entry.measuredProgress)
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(.secondary)
                    } else if entry.measuredPercent > 0 && entry.measuredPercent < 100 {
                        Text("\(Int(entry.measuredPercent.rounded()))%")
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(.secondary)
                    }

                    Spacer(minLength: 0)
                }

                if entry.typeBadge != nil || unlockedOn != nil || rarity != nil {
                    HStack(spacing: 8) {
                        if let badge = entry.typeBadge {
                            Text(settings.localized(badge.title))
                                .font(.caption2.weight(.bold))
                                .foregroundStyle(badge.color)
                                .padding(.horizontal, 6)
                                .padding(.vertical, 2)
                                .background(badge.color.opacity(0.16), in: Capsule())
                        }
                        if let unlockedOn {
                            Label(unlockedOn.formatted(date: .abbreviated, time: .omitted), systemImage: "calendar")
                        }
                        if let rarity {
                            Label(rarity, systemImage: "person.2.fill")
                                .accessibilityLabel(String(format: settings.localized("Unlocked by %@ of players"), rarity))
                        }
                    }
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.secondary)
                }
            }
        }
        .padding(.vertical, 4)
    }

    private var unlockedOn: Date? {
        entry.isUnlocked ? entry.unlockDate : nil
    }

    // Share of players with it, in the mode being played; the server sends 100 when it has no figure.
    private var rarity: String? {
        let value = hardcore ? entry.rarityHardcore : entry.rarity
        guard value > 0, value < 100 else { return nil }
        return value.formatted(.number.precision(.fractionLength(value < 10 ? 1 : 0))) + "%"
    }

    @ViewBuilder
    private var badge: some View {
        if let path = entry.badgePath,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 46, height: 46)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
                .opacity(entry.isUnlocked ? 1 : 0.55)
        } else {
            Image(systemName: entry.isUnlocked ? "trophy.fill" : "lock.fill")
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(entry.isUnlocked ? .yellow : .secondary)
                .frame(width: 46, height: 46)
                .background(.secondary.opacity(0.12), in: RoundedRectangle(cornerRadius: 8, style: .continuous))
        }
    }

    private var statusText: String {
        if entry.isUnsupported { return settings.localized("Unsupported") }
        if entry.isUnofficial { return settings.localized("Unofficial") }
        if entry.isUnlocked { return settings.localized("Unlocked") }
        if entry.isActiveChallenge { return settings.localized("Active") }
        return settings.localized("Locked")
    }

    private var statusIcon: String {
        if entry.isUnsupported { return "exclamationmark.triangle.fill" }
        if entry.isUnofficial { return "sparkles" }
        if entry.isUnlocked { return "checkmark.seal.fill" }
        if entry.isActiveChallenge { return "flame.fill" }
        return "lock.fill"
    }

    private var statusColor: Color {
        if entry.isUnsupported { return .orange }
        if entry.isUnofficial { return .purple }
        if entry.isUnlocked { return .green }
        if entry.isActiveChallenge { return .red }
        return .secondary
    }
}
