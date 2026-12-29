// RetroAchievementsIndicatorOverlay.swift — live challenge icons, progress and leaderboard trackers
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

struct RetroAchievementsIndicator: Identifiable, Equatable {
    let id: Int
    let title: String
    let text: String
    let badgePath: String

    init(dictionary: [ARMSX2RAStateKey: Any]) {
        id = (dictionary[.id] as? NSNumber)?.intValue ?? 0
        title = dictionary[.title] as? String ?? ""
        text = dictionary[.text] as? String ?? ""
        badgePath = dictionary[.badgePath] as? String ?? ""
    }
}

struct RetroAchievementsIndicatorOverlay: View {
    private struct Snapshot: Equatable {
        var challenges: [RetroAchievementsIndicator] = []
        var progress: RetroAchievementsIndicator?
        var trackers: [RetroAchievementsIndicator] = []
        var position = 0

        var isEmpty: Bool { challenges.isEmpty && progress == nil && trackers.isEmpty }
    }

    @State private var snapshot = Snapshot()
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    let safeAreaInsets: UIEdgeInsets

    var body: some View {
        let alignment = AchievementPopup.alignment(for: snapshot.position)
        VStack(alignment: alignment.horizontal, spacing: 6) {
            if !snapshot.challenges.isEmpty {
                HStack(spacing: 6) {
                    ForEach(snapshot.challenges) { challenge in
                        IndicatorBadge(path: challenge.badgePath, symbol: "flame.fill", size: 34)
                            .accessibilityLabel(challenge.title)
                    }
                }
            }
            if let progress = snapshot.progress {
                HStack(spacing: 8) {
                    IndicatorBadge(path: progress.badgePath, symbol: "chart.bar.fill", size: 26)
                    Text(progress.text)
                        .font(.footnote.monospacedDigit().weight(.semibold))
                }
                .indicatorCapsule()
                .accessibilityElement(children: .combine)
                .accessibilityLabel("\(progress.title), \(progress.text)")
            }
            ForEach(snapshot.trackers) { tracker in
                Label(tracker.text, systemImage: "stopwatch")
                    .font(.footnote.monospacedDigit().weight(.semibold))
                    .indicatorCapsule()
            }
        }
        .scaleEffect(AchievementPopup.scale, anchor: AchievementPopup.anchor(for: alignment))
        .padding(.top, max(safeAreaInsets.top, 8) + (snapshot.position == 2 ? 48 : 0))
        .padding(.bottom, max(safeAreaInsets.bottom, 8))
        .padding(.horizontal, max(max(safeAreaInsets.left, safeAreaInsets.right), 10))
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: alignment)
        .allowsHitTesting(false)
        .animation(reduceMotion ? nil : .easeOut(duration: 0.2), value: snapshot.isEmpty)
        .onAppear(perform: refresh)
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsIndicatorsChanged)) { _ in refresh() }
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsStateChanged)) { _ in refresh() }
    }

    private func refresh() {
        let raw = ARMSX2Bridge.retroAchievementsIndicators()
        func list(_ key: ARMSX2RAStateKey) -> [RetroAchievementsIndicator] {
            (raw[key] as? [[ARMSX2RAStateKey: Any]] ?? []).map(RetroAchievementsIndicator.init)
        }
        let next = Snapshot(
            challenges: list(.challenges),
            progress: list(.progress).first,
            trackers: list(.trackers),
            position: (raw[.overlayPosition] as? NSNumber)?.intValue ?? 0
        )
        if next != snapshot { snapshot = next }
    }
}

/// Where and how large the pop-ups are, chosen in PS2 Mode.
@MainActor
enum AchievementPopup {
    /// Positions count from the top left, row by row, as the core's AchievementOverlayPosition does.
    static let position = Setting<Int>(section: "ARMSX2iOS/UI", key: "AchievementPopupPosition", default: 1, codec: .int)
    static let percent = Setting<Int>(section: "ARMSX2iOS/UI", key: "AchievementPopupScale", default: 100, codec: .int)
    static let soundVolume = Setting<Int>(section: "ARMSX2iOS/UI", key: "AchievementSoundVolume", default: 100, codec: .int)
    static var scale: CGFloat { CGFloat(min(max(percent.load(), 50), 250)) / 100 }

    static func alignment(for position: Int) -> Alignment {
        let all: [Alignment] = [.topLeading, .top, .topTrailing, .leading, .center, .trailing,
                                .bottomLeading, .bottom, .bottomTrailing]
        return all.indices.contains(position) ? all[position] : .topLeading
    }

    static func anchor(for alignment: Alignment) -> UnitPoint {
        UnitPoint(x: alignment.horizontal == .leading ? 0 : alignment.horizontal == .trailing ? 1 : 0.5,
                  y: alignment.vertical == .top ? 0 : alignment.vertical == .bottom ? 1 : 0.5)
    }
}

private struct IndicatorBadge: View {
    let path: String
    let symbol: String
    let size: CGFloat

    var body: some View {
        if let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: size, height: size)
                .clipShape(RoundedRectangle(cornerRadius: size / 5, style: .continuous))
        } else {
            Image(systemName: symbol)
                .font(.system(size: size * 0.5, weight: .semibold))
                .foregroundStyle(.yellow)
                .frame(width: size, height: size)
                .background(.black.opacity(0.6), in: RoundedRectangle(cornerRadius: size / 5, style: .continuous))
        }
    }
}

private extension View {
    func indicatorCapsule() -> some View {
        foregroundStyle(.white)
            .padding(.horizontal, 10)
            .padding(.vertical, 6)
            .background(.black.opacity(0.6), in: Capsule())
    }
}
