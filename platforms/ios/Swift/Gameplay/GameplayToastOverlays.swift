// GameplayToastOverlays.swift — the game screen's status and RetroAchievements toasts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

struct GameplayToastOverlays: View {
    let feedback: GameplayFeedback
    @ObservedObject private var statusBanner: TransientBannerController<String>
    @ObservedObject private var achievementsBanner: TransientBannerController<RetroAchievementsToast>

    init(feedback: GameplayFeedback) {
        self.feedback = feedback
        statusBanner = feedback.statusBanner
        achievementsBanner = feedback.achievementsBanner
    }

    private var displaySafeAreaInsets: UIEdgeInsets {
        UIApplication.shared.appWindowScene?.windows.first?.safeAreaInsets ?? .zero
    }

    var body: some View {
        Color.clear
            .overlay {
                RetroAchievementsIndicatorOverlay(safeAreaInsets: displaySafeAreaInsets)
            }
            .overlay(alignment: AchievementPopup.alignment(for: AchievementPopup.position.load())) {
                retroAchievementsToastOverlay
            }
            .onChange(of: statusBanner.generation) { oldGeneration, newGeneration in
                guard newGeneration > oldGeneration else { return }
                MenuAudioPackManager.shared.playEvent(.uiToast)
                AccessibilityNotification.Announcement(statusBanner.content ?? "").post()
            }
            .onChange(of: achievementsBanner.generation) { oldGeneration, newGeneration in
                guard newGeneration > oldGeneration else { return }
                MenuAudioPackManager.shared.playEvent(.achievementToast)
                guard let toast = achievementsBanner.content else { return }
                AccessibilityNotification.Announcement(
                    [toast.categoryTitle, toast.title, toast.message].filter { !$0.isEmpty }.joined(separator: ", ")
                ).post()
            }
            .onReceive(NotificationCenter.default.publisher(for: DiscordPresence.friendArrived)) { note in
                guard let friend = note.object as? DiscordFriend else { return }
                let settings = SettingsStore.shared
                feedback.presentRetroAchievementsToast(title: "\(friend.name) \(settings.localized("is now online"))", message: friend.game, badgePath: "", duration: nil,
                                                       categoryTitle: settings.localized("Friends"), symbolName: "person.2.fill")
            }
    }

    @ViewBuilder
    private var retroAchievementsToastOverlay: some View {
        if let retroAchievementsToast = achievementsBanner.content {
            let alignment = AchievementPopup.alignment(for: AchievementPopup.position.load()), scale = AchievementPopup.scale
            let sides = max(max(displaySafeAreaInsets.left, displaySafeAreaInsets.right), 14)
            let width = (UIApplication.shared.appWindowScene?.windows.first?.bounds.width ?? 420) - 2 * sides
            HStack(spacing: 12) {
                retroAchievementsBadge(
                    path: retroAchievementsToast.badgePath,
                    imageData: retroAchievementsToast.imageData,
                    fallbackSystemImage: retroAchievementsToast.symbolName ?? "trophy.fill"
                )

                VStack(alignment: .leading, spacing: 2) {
                    HStack(spacing: 4) {
                        if let symbolName = retroAchievementsToast.symbolName {
                            Image(systemName: symbolName)
                        }
                        Text(retroAchievementsToast.categoryTitle)
                    }
                    .font(.caption.weight(.bold))
                    .foregroundStyle(.yellow)
                    Text(retroAchievementsToast.title)
                        .font(.callout.weight(.semibold))
                        .foregroundStyle(.white)
                        .lineLimit(1)
                    if !retroAchievementsToast.message.isEmpty {
                        Text(retroAchievementsToast.message)
                            .font(.caption)
                            .foregroundStyle(.white.opacity(0.82))
                            .lineLimit(2)
                    }
                }

                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 10)
            .frame(maxWidth: min(390, width / scale))
            .background(.black.opacity(0.78), in: RoundedRectangle(cornerRadius: 16, style: .continuous))
            .overlay {
                RoundedRectangle(cornerRadius: 16, style: .continuous)
                    .stroke(.white.opacity(0.12), lineWidth: 1)
            }
            .scaleEffect(scale, anchor: AchievementPopup.anchor(for: alignment))
            .padding(.top, alignment.vertical == .top ? max(displaySafeAreaInsets.top, 54) : 0)
            .padding(.bottom, alignment.vertical == .bottom ? max(displaySafeAreaInsets.bottom, 24) : 0)
            .padding(.horizontal, sides)
            .allowsHitTesting(false)
            .transition(alignment.vertical == .center ? .opacity : .opacity.combined(with: .move(edge: alignment.vertical == .top ? .top : .bottom)))
        }
    }

    @ViewBuilder
    private func retroAchievementsBadge(
        path: String?,
        imageData: Data? = nil,
        fallbackSystemImage: String = "trophy.fill"
    ) -> some View {
        if let imageData,
           let image = UIImage(data: imageData) {
            Image(uiImage: image)
                .resizable()
                .scaledToFill()
                .frame(width: 58, height: 42)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
        } else if let path,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 42, height: 42)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
        } else {
            Image(systemName: fallbackSystemImage)
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(.yellow)
                .frame(width: 42, height: 42)
                .background(.white.opacity(0.12), in: RoundedRectangle(cornerRadius: 8, style: .continuous))
        }
    }
}
