// GameScreenToasts.swift — the game screen's status toast, live preview toast and its exit overlay
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RetroAchievementsToast: Equatable {
    let categoryTitle: String
    let title: String
    let message: String
    let badgePath: String?
    let symbolName: String?
    let imageData: Data?
}

/// Isolates rapid Per-Game value updates from `GameScreenView`'s large render tree. The toast is
/// the only view which observes this object, so holding Left/Right no longer invalidates Metal,
/// virtual-pad, Quick Menu, and overlay layout on every repeated percentage step.
@MainActor
@Observable
final class PerGameLivePreviewToastState {
    private(set) var status: PerGameLivePreviewStatus?

    func present(_ next: PerGameLivePreviewStatus) {
        guard status?.value != next.value else { return }
        withAnimation(.easeOut(duration: 0.14)) {
            status = next
        }
    }

    func clear() {
        guard status != nil else { return }
        withAnimation(.easeIn(duration: 0.14)) {
            status = nil
        }
    }
}

private struct StatusToastLabel: View {
    let message: String

    var body: some View {
        Text(message)
            .font(.callout.weight(.semibold))
            .foregroundStyle(.white)
            .multilineTextAlignment(.center)
            .padding(.horizontal, 14)
            .padding(.vertical, 10)
            .background(.black.opacity(0.72), in: RoundedRectangle(cornerRadius: 20, style: .continuous))
    }
}

/// The status message during play, at the foot of the game or the nearest spot that leaves every button free.
struct GameplayStatusToast: View {
    @ObservedObject var banner: TransientBannerController<String>
    /// The middle of the message's lower edge, in the points of `taken`.
    let foot: CGPoint
    let taken: () -> [CGRect]

    var body: some View {
        if let message = banner.content {
            ClearSpotLayout(foot: foot, taken: taken()) { StatusToastLabel(message: message) }
                // Spots are in left-to-right points.
                .environment(\.layoutDirection, .leftToRight)
                .allowsHitTesting(false)
                .transition(.opacity)
        }
    }
}

private struct ClearSpotLayout: Layout {
    let foot: CGPoint
    let taken: [CGRect]

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        proposal.replacingUnspecifiedDimensions()
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        let area = CGRect(origin: .zero, size: bounds.size).insetBy(dx: 14, dy: 8)
        for view in subviews {
            // A small screen can have room only for a narrower message.
            let sizes = [360, 300, 240, 180].map { view.sizeThatFits(ProposedViewSize(width: min($0, area.width), height: nil)) }
            func wanted(_ size: CGSize) -> CGPoint { CGPoint(x: foot.x, y: foot.y - size.height / 2) }
            let size = sizes.first { padClearSpot(near: wanted($0), size: $0, in: area, taken: taken) != nil } ?? sizes[0]
            let spot = padClearSpot(near: wanted(size), size: size, in: area, taken: taken) ?? wanted(size)
            view.place(at: CGPoint(x: bounds.minX + spot.x, y: bounds.minY + spot.y), anchor: .center, proposal: ProposedViewSize(size))
        }
    }
}

struct GameScreenStatusToastOverlay: View {
    let livePreview: PerGameLivePreviewToastState?
    @ObservedObject var fallback: TransientBannerController<String>
    let edge: Edge

    private var horizontalPadding: CGFloat {
        let insets = UIApplication.shared.appWindowScene?.windows.first?.safeAreaInsets ?? .zero
        return max(insets.left, insets.right, 14)
    }

    var body: some View {
        if let message = livePreview?.status?.value ?? fallback.content {
            StatusToastLabel(message: message)
                // The same Text remains mounted while its number rolls in the direction of the
                // adjustment. This avoids repeatedly transitioning an entire toast in and out.
                .contentTransition(
                    .numericText(
                        countsDown: livePreview?.status?.countsDown ?? false
                    )
                )
                .animation(.easeOut(duration: 0.14), value: message)
                .padding(edge == .top ? .top : .bottom, edge == .top ? 14 : 24)
                .padding(.horizontal, horizontalPadding)
                .allowsHitTesting(false)
                .transition(.opacity.combined(with: .move(edge: edge)))
        }
    }
}

/// Owns all input while the live game image is exposed. The first command is
/// consumed here, rather than being delivered to either gameplay or the
/// invisible Per-Game Settings graph, and requests restoration of the editor.
struct PerGameLivePreviewExitOverlay: View {
    let controllerInput: MenuControllerInputRouter?
    let stopsWithCircle: Bool
    let onExit: () -> Void

    @Environment(\.uiContentTextColour) private var textColour
    @State private var exitRequested = false

    var body: some View {
        ZStack(alignment: .top) {
            Color.clear
                .contentShape(Rectangle())
                .ignoresSafeArea()
                .onTapGesture {
                    requestExit(fromController: false)
                }

            Label(
                stopsWithCircle
                    ? "Tap or press Circle to return"
                    : "Tap or press any button to return",
                systemImage: "gamecontroller.fill"
            )
            .font(.callout.weight(.semibold))
            .foregroundStyle(textColour)
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .glassSurface(
                clear: false,
                forceClear: false,
                cornerRadius: 22
            )
            .padding(.horizontal, 20)
            .padding(.top, 22)
            .allowsHitTesting(false)
        }
        .onAppear {
            controllerInput?.setNavigationCaptured(
                true,
                owner: MenuControllerNavigationCaptureOwner
                    .perGameLivePreview,
                priority: 1_000
            )
        }
        .onDisappear {
            controllerInput?.setNavigationCaptured(
                false,
                owner: MenuControllerNavigationCaptureOwner
                    .perGameLivePreview,
                priority: 1_000
            )
        }
        .onChange(of: controllerInput?.latestEvent) { _, event in
            guard let event,
                  event.captureOwner
                    == MenuControllerNavigationCaptureOwner
                        .perGameLivePreview else { return }
            if event.command == .back {
                requestExit(fromController: true)
            } else if stopsWithCircle,
                      event.command.horizontalComponent != nil {
                _ = controllerInput?.adjustPerGameLivePreview(event.command)
            } else if !stopsWithCircle {
                requestExit(fromController: true)
            }
        }
    }

    private func requestExit(fromController: Bool) {
        guard !exitRequested else { return }
        exitRequested = true
        if fromController {
            controllerInput?.playFeedback(.back)
        } else {
            MenuAudioPackManager.shared.playEvent(.return)
            controllerInput?.playTouchHaptics(.back)
        }
        onExit()
    }
}
