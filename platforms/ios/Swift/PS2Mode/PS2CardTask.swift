// PS2CardTask.swift — a save copied or deleted, or a card formatted, on its own page
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// Asked and shown in place, as the BIOS does it: a copy's destination, then "Are you sure?" (and, when
/// the destination has the save already, whether to write over it), then the change with a line saying
/// what is happening, then how it went. It has the buttons while it is up.
@MainActor
final class PS2CardTask {
    typealias Card = (slot: Int, file: URL)

    enum Kind {
        case copy, delete, format
    }

    private enum Step {
        case destination, ask, overwrite, working, done
    }

    /// Fields a copy's icon takes to stand up once it is written.
    private static let standing: Float = 40

    let kind: Kind
    private let card: Card, target: Card?, folder: String
    private let finished: @MainActor (PS2Saves.Result?) -> Void
    private weak var controller: PS2Controller?
    private var step: Step
    private var startedAt: Float = 0, endedAt: Float = 0
    private var result: PS2Saves.Result?
    /// The cursor: the BIOS starts it on Yes for a copy, on No for the rest.
    private(set) var isYes: Bool

    /// `card` has the save in `folder`, or is the one to format; `target` is where a copy goes.
    /// `finished` gets how it went once Circle closes it, or nil when it was turned down.
    init(_ kind: Kind, controller: PS2Controller, card: Card, folder: String? = nil, target: Card? = nil,
         finished: @escaping @MainActor (PS2Saves.Result?) -> Void = { _ in }) {
        (self.kind, self.controller, self.card, self.target, self.folder) = (kind, controller, card, target, folder ?? "")
        (step, isYes, self.finished) = (kind == .copy ? .destination : .ask, kind == .copy, finished)
    }

    // MARK: What its page shows

    var isChoosingTarget: Bool { step == .destination }
    var isAsking: Bool { step == .ask || step == .overwrite }
    var targetName: String? { target.map { PS2Menus.cardName($0.slot) } }

    var title: String {
        switch kind {
        case .copy: ps2Text("Copy")
        case .delete: ps2Text("Delete")
        case .format: ps2Text("Format now?")
        }
    }

    var footLine: String? {
        switch (step, kind) {
        case (.destination, _): ps2Text("Select destination for copying to.")
        case (.overwrite, _): ps2Text("Do you wish to overwrite previous data?")
        case (.ask, _): nil
        case (.working, .copy): ps2Text("Copying... Do not remove memory cards.")
        case (.working, .delete): ps2Text("Deleting... Do not remove memory card.")
        case (.working, .format): ps2Text("Formatting...") + "\n" + ps2Text("Do not remove memory card.")
        case (.done, .copy): failure ?? ps2Text(isSettled ? "Copy completed." : "Copying... Do not remove memory cards.")
        case (.done, .delete): failure ?? ps2Text("Delete completed.")
        case (.done, .format): failure ?? ps2Text("Formatting completed.")
        }
    }

    /// None while the change runs, Back once it is over.
    var hints: [(button: PS2MenuButton, label: String)] {
        switch step {
        case .working: []
        case .done: isSettled ? [(.circle, ps2Text("Back"))] : []
        default: [(.cross, ps2Text("Enter")), (.circle, ps2Text("Back"))]
        }
    }

    /// How much of a deleted save's icon is left: it shrinks away to the floor.
    var iconLeft: Float {
        switch step {
        case .working where kind == .delete: min(max(1 - (frame - startedAt - 44) / 38, 0), 1)
        case .done where kind == .delete && result == .ok: 0
        default: 1
        }
    }

    /// How far a copy's icon stands: low while it is written, up once it is.
    var copyShown: Float {
        switch step {
        case .working where kind == .copy: 0.55
        case .done where kind == .copy && result == .ok: min(1, 0.55 + 0.45 * (frame - endedAt) / Self.standing)
        default: 0
        }
    }

    /// What went wrong, or nil when it went through.
    private var failure: String? {
        let name = PS2Menus.cardName((target ?? card).slot)
        return switch result {
        case nil, .ok: nil
        case .noSpace: ps2Text("There is not enough free space on %@.", name)
        case .exists: ps2Text("%@ already has this data.", name)
        case .unformatted: ps2Text("%@ is not formatted.", name)
        case .unsupported: ps2Text("Saves can be copied and deleted on 8 MB memory cards.")
        case .protected: ps2Text("This data is protected and cannot be copied.")
        case .failed: ps2Text("The memory card could not be changed. It is as it was.")
        }
    }

    /// How it went is on the screen: a copy's icon has stood up first.
    private var isSettled: Bool { step == .done && (kind != .copy || result != .ok || frame - endedAt >= Self.standing) }
    private var frame: Float { controller?.frame ?? 0 }

    // MARK: The buttons

    func move(_ controller: PS2Controller, _ dx: Int) {
        guard isAsking, dx != 0, isYes != (dx < 0) else { return }
        isYes = dx < 0
        controller.onSound(.sideways)
    }

    func confirm(_ controller: PS2Controller) {
        switch step {
        case .destination:
            controller.onSound(.enter)
            step = .ask
        case .ask, .overwrite:
            guard isYes else { return close(controller, nil) }
            controller.onSound(.enter)
            if step == .ask, kind == .copy, let target, PS2Saves.has(folder, on: target.file) {
                (step, isYes) = (.overwrite, false)
            } else {
                start(controller, overwriting: step == .overwrite)
            }
        case .working, .done: break
        }
    }

    /// Circle: turned down before the change, closed once how it went is showing, nothing while it runs.
    func back(_ controller: PS2Controller) {
        switch step {
        case .destination, .ask, .overwrite: close(controller, nil)
        case .working: break
        case .done: if isSettled { close(controller, result) }
        }
    }

    private func close(_ controller: PS2Controller, _ result: PS2Saves.Result?) {
        controller.cardTask = nil
        controller.onSound(.back)
        finished(result)
    }

    private func start(_ controller: PS2Controller, overwriting: Bool) {
        step = .working
        startedAt = controller.frame
        let (kind, card, folder, target) = (kind, card.file, folder, target?.file)
        Task {
            let result = await Task.detached(priority: .userInitiated) { () -> PS2Saves.Result in
                switch kind {
                case .copy: target.map { PS2Saves.copy(folder, from: card, to: $0, overwriting: overwriting) } ?? .failed
                case .delete: PS2Saves.delete(folder, from: card)
                case .format: PS2Saves.format(card)
                }
            }.value
            // At the BIOS's own pace: its pictures take their time even when the change is quicker.
            let least: Float = switch kind {
            case .copy: 110
            case .delete: 90
            case .format: 150
            }
            while self.controller != nil, frame - startedAt < least { try? await Task.sleep(for: .milliseconds(8)) }
            (self.result, endedAt, step) = (result, frame, .done)
            if result != .ok { self.controller?.onSound(.error) }
        }
    }
}
#endif
