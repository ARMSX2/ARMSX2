// PadShortcut.swift — commands the touch pad can have a button for
// SPDX-License-Identifier: GPL-3.0+

/// Each is a piece of the pad layout that stays off the pad until the editor adds it.
enum PadShortcut: String, CaseIterable, Identifiable {
    case fastForward = "fastforward", saveState = "savestate", loadState = "loadstate"
    case undo = "undostate", screenshot, performance

    var id: String { rawValue }

    var title: String {
        switch self {
        case .fastForward: "Fast Forward"
        case .saveState: "Save Game State"
        case .loadState: "Load Game State"
        case .undo: "Undo Save State"
        case .screenshot: "Save Screenshot"
        case .performance: "Performance Overlay"
        }
    }

    var symbol: String {
        switch self {
        case .fastForward: "forward.fill"
        case .saveState: "tray.and.arrow.down.fill"
        case .loadState: "tray.and.arrow.up.fill"
        case .undo: "arrow.uturn.backward"
        case .screenshot: "camera.fill"
        case .performance: "speedometer"
        }
    }
}
