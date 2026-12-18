// QuickMenuView+Capture.swift — the pause menu's Graphics Capture row and its card
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

extension QuickMenuView {
    private typealias TargetID = QuickMenuNavigationGraph.ControllerTargetID

    /// The capture row's targets; empty without a game.
    var captureTargets: [String] {
        guard vmMenuAvailable else { return [] }
        switch capture {
        case .ready: return [TargetID.captureReport, TargetID.captureKeep]
        case .kept: return [TargetID.graphicsCapture, TargetID.captureShare]
        default: return [TargetID.graphicsCapture]
        }
    }

    @ViewBuilder var graphicsCaptureRows: some View {
        if vmMenuAvailable {
            if case .ready(let files, let picture) = capture {
                captureCard(files, picture: picture)
            } else {
                OverlayActionRow(
                    controllerNavigationID: TargetID.graphicsCapture,
                    label: settings.localized("Graphics Capture"),
                    systemImage: "camera.viewfinder",
                    trailingValue: capture == .running ? settings.localized("Capturing…") : nil
                ) {
                    onCapture(.capture)
                }
                .accessibilityHint(settings.localized("Runs the game for a moment and records how it draws the screen"))
                switch capture {
                case .kept:
                    captureLine("Saved in Files > ARMSX2 > Graphics Captures.")
                    OverlayActionRow(
                        controllerNavigationID: TargetID.captureShare,
                        label: settings.localized("Share"),
                        systemImage: "square.and.arrow.up"
                    ) {
                        onCapture(.share)
                    }
                case .failed(let failure):
                    captureLine(failure.message)
                case .running where captureFinishing:
                    captureLine("Finishing the graphics capture…")
                default:
                    EmptyView()
                }
            }
        }
    }

    private func captureCard(_ files: GSCaptureFiles, picture: UIImage?) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            if let picture {
                Image(uiImage: picture)
                    .resizable()
                    .scaledToFit()
                    .frame(maxHeight: 120)
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                    .accessibilityHidden(true)
            }
            captureLine(String(format: settings.localized("Graphics capture ready · %@"),
                               ByteCountFormatter.string(fromByteCount: files.bytes, countStyle: .file)))
            OverlayActionRow(
                controllerNavigationID: TargetID.captureReport,
                label: settings.localized("Report It"),
                systemImage: "exclamationmark.bubble"
            ) {
                onCapture(.report)
            }
            OverlayActionRow(
                controllerNavigationID: TargetID.captureKeep,
                label: settings.localized("Keep Only"),
                systemImage: "tray.and.arrow.down"
            ) {
                onCapture(.keep)
            }
        }
    }

    private func captureLine(_ text: String) -> some View {
        Text(settings.localized(text))
            .font(.footnote)
            .foregroundStyle(OverlayTheme.textSecondary)
            .fixedSize(horizontal: false, vertical: true)
    }
}
