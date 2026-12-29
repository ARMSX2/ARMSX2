// GameLibraryControllerCoordinator+Folders.swift — Opening folders and picking or dropping games, by touch and controller
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

extension GameLibraryControllerCoordinator {
    func openFolder(_ id: String, at anchor: UnitPoint = .center) {
        libraryScrollRestoreState.openedFolder = (id, anchor)
        library.arrangement.open(id)
        if controllerNavigationActive { controllerSelectedGameID = library.arrangement.items.first?.id }
        MenuAudioPackManager.shared.playEvent(.select)
        sharedMenuControllerInput?.playTouchHaptics(.destination)
    }

    func closeFolder() {
        // A search has no tile to go back to, so the game stays selected.
        let folder = library.arrangement.searchResults == nil ? library.arrangement.openFolderID : controllerSelectedGameID
        library.arrangement.open(nil)
        if controllerNavigationActive { controllerSelectedGameID = folder }
        MenuAudioPackManager.shared.playEvent(.return)
        sharedMenuControllerInput?.playTouchHaptics(.back)
    }

    /// Touch gets the system keyboard, which has every language. A controller can't type on it.
    func openSearch() {
        searchDraft = library.arrangement.searchResults?.name ?? ""
        if controllerInput?.isControllerNavigationEnabled == true {
            showsSearchKeyboard = true
        } else {
            showsSearchField = true
        }
    }

    func search(_ text: String) {
        showsSearchKeyboard = false
        let text = text.trimmingCharacters(in: .whitespacesAndNewlines)
        if text.isEmpty {
            if library.arrangement.searchResults != nil { closeFolder() }
        } else if !library.arrangement.search(text) {
            gameActionTitle = "Search Games"
            gameActionMessage = settings.localized("Nothing here matches that search.")
        } else if controllerInput != nil {
            controllerInput?.setNavigationZone(.library)
            _ = selectInitialControllerGame(preferLast: false)
        }
    }

    func toggleNewFolderGame(_ game: ISOEntry) {
        guard let members = library.arrangement.newFolder?.members else { return }
        if members.contains(game.libraryKey) {
            library.arrangement.newFolder?.members.removeAll { $0 == game.libraryKey }
        } else {
            library.arrangement.newFolder?.members.append(game.libraryKey)
        }
        sharedMenuControllerInput?.playTouchHaptics(.activate)
    }

    func dropLibraryItem(outOfFolder: Bool = false) -> Bool {
        guard library.arrangement.drop(outOfFolder: outOfFolder) else { return false }
        sharedMenuControllerInput?.playTouchHaptics(.activate)
        return true
    }

    /// Returns false for the commands that work as usual: moving around, and opening or leaving a folder.
    func handleControllerEditingCommand(_ command: MenuControllerCommand) -> Bool {
        let arrangement = library.arrangement
        controllerInput?.setNavigationZone(.library)
        switch command {
        case .up, .upRight, .right, .downRight, .down, .downLeft, .left, .upLeft:
            // The toolbar and the tab bar stay out of reach until the library is done.
            controllerInput?.playFeedback(moveControllerSelection(command) ? .move(command) : .boundary)
        case .activate where arrangement.newFolder != nil:
            if let game = controllerSelectedGame { toggleNewFolderGame(game) }
        case .back where arrangement.newFolder != nil:
            arrangement.newFolder = nil
            controllerInput?.playFeedback(.back)
        case .showContextMenu where arrangement.newFolder?.members.isEmpty == false:
            arrangement.createNewFolder()
            controllerInput?.playFeedback(.activate)
        case .back where arrangement.openFolderID == nil:
            arrangement.endEditing(keepingChanges: true)
            controllerInput?.playFeedback(.back)
        case .showContextMenu where controllerSelectedGame != nil && arrangement.isEditing:
            arrangement.showsViewOptions = true
            controllerInput?.playFeedback(.contextMenu)
        case .back,
             .activate where controllerSelectedGame == nil,
             .showContextMenu where controllerSelectedGame == nil && arrangement.newFolder == nil:
            return false
        default:
            controllerInput?.playFeedback(.boundary)
        }
        return true
    }
}
