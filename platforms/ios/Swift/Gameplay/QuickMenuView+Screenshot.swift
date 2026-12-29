// QuickMenuView+Screenshot.swift — The pause menu's Save Screenshot row
// SPDX-License-Identifier: GPL-3.0+

import Photos
import SwiftUI

enum GameScreenshot {
    /// Saves what the game drew, without menus or touch controls, and returns the word for how it went.
    nonisolated static func save() async -> String {
        guard let png = await ARMSX2Bridge.capturePausedFrame() else { return "Not saved" }
        guard await PHPhotoLibrary.requestAuthorization(for: .addOnly) == .authorized else { return "No Photos access" }
        do {
            try await PHPhotoLibrary.shared().performChanges {
                PHAssetCreationRequest.forAsset().addResource(with: .photo, data: png, options: nil)
            }
            return "Saved"
        } catch {
            return "Not saved"
        }
    }
}

extension QuickMenuView {
    @ViewBuilder var screenshotRow: some View {
        if vmMenuAvailable {
            OverlayActionRow(
                controllerNavigationID: QuickMenuNavigationGraph.ControllerTargetID.screenshot,
                label: settings.localized("Save Screenshot"),
                systemImage: "camera",
                trailingValue: screenshotStatus.map(settings.localized),
                action: saveScreenshot
            )
            .accessibilityHint(settings.localized("Saves a picture of the game to Photos"))
        }
    }

    func saveScreenshot() {
        guard screenshotStatus != "Saving…" else { return }
        // Asked once by iOS. After a no, only its Settings can turn it back on.
        guard PHPhotoLibrary.authorizationStatus(for: .addOnly) != .denied else {
            screenshotStatus = "No Photos access"
            return ControllerPrompt.shared.ask(
                settings.localized("No Photos access"),
                message: settings.localized("Turn on Photos for ARMSX2 in the iOS Settings. iOS can close ARMSX2 when you change it, so save your game first."),
                actions: [
                    .cancel,
                    .init(title: settings.localized("Open Settings")) {
                        if let url = URL(string: UIApplication.openSettingsURLString) { UIApplication.shared.open(url) }
                    },
                ]
            )
        }
        screenshotStatus = "Saving…"
        Task { screenshotStatus = await GameScreenshot.save() }
    }
}
