// PadDefaultLayout.swift — the built-in pad, sized for the area it is drawn in
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Each thumb's controls hang from their own bottom corner at one size, and shrink together only where they would not fit.
struct PadDefaultLayout {
    private(set) var positions: [String: PadGroupPosition] = [:]
    let scale: CGFloat

    private static let portraitHeight: CGFloat = 446

    /// How far the home indicator lifts a portrait pad.
    private static func rise(_ bottom: CGFloat) -> CGFloat { max(bottom - 14, 0) * 0.6 }

    static func minimumDeckHeight(bottom: CGFloat) -> CGFloat {
        portraitHeight * PadPortraitFit.outerMinimumScale + rise(bottom)
    }

    /// The portrait pad as `PadPortraitFit` expects a stored one: full size, on the reference deck.
    static func reference(deckWidth: CGFloat, stickScale: CGFloat) -> [String: PadGroupPosition] {
        PadDefaultLayout(size: CGSize(width: deckWidth, height: portraitHeight), landscape: false, stickScale: stickScale)
            .positions.mapValues {
                var p = $0
                p.y *= portraitHeight / PadPortraitFit.referenceDeckHeight
                return p
            }
    }

    /// `side` and `bottom` are the safe area insets that reach into `size`.
    init(size: CGSize, side: CGFloat = 0, bottom: CGFloat = 0, landscape: Bool, stickScale: CGFloat) {
        // A view can be laid out at no size first.
        let size = CGSize(width: max(size.width, 1), height: max(size.height, 1))
        let margin = max(side, 10), rise = landscape ? 0 : Self.rise(bottom)
        let full = landscape ? CGSize(width: 616, height: 388) : CGSize(width: 360, height: Self.portraitHeight)
        let u = max(min(1, (size.width - 2 * margin) / full.width, (size.height - rise) / full.height), 0.5)
        scale = u
        // A tall screen is held above its corners.
        let foot = size.height - rise - max(0, size.height - (landscape ? 500 : 640)) * 0.33
        let spare = min(max(foot / u - full.height, 0), landscape ? 45 : 60)
        let middle = (size.width / 2 - margin) / u

        // At full size: `x` runs in from the margin on the piece's own side, `y` up from the foot.
        func put(_ ids: String..., x: CGFloat, y: CGFloat, _ drawn: CGSize, touch: CGSize) {
            for id in ids {
                let base = padEditorBaseSize(for: id, isLandscape: landscape, analogStickScale: 1)
                let button = padEditorBaseSize(for: PadLayoutStore.clusterMembers[id]?.first ?? id, isLandscape: landscape, analogStickScale: 1)
                let inset = (margin + x * u) / size.width
                positions[id] = PadGroupPosition(
                    x: ["dpad", "l1", "l2", "l3", "lstick", "select"].contains(id) || PadShortcut(rawValue: id) != nil ? inset : 1 - inset,
                    y: (foot - y * u) / size.height,
                    scaleX: drawn.width * u / base.width,
                    scaleY: drawn.height * u / base.height,
                    hitScaleX: touch.width * u / max(button.width, PadLayoutMetrics.minimumTouchLength),
                    hitScaleY: touch.height * u / max(button.height, PadLayoutMetrics.minimumTouchLength)
                )
            }
        }
        func square(_ length: CGFloat) -> CGSize { CGSize(width: length, height: length) }

        let clusters = (landscape ? 184 : 239) + spare * 0.4
        put("dpad", x: 74, y: clusters, square(140), touch: square(58.8))
        put("action", x: 94, y: clusters, square(185.6), touch: square(58))

        let l1 = (landscape ? 305 : 360) + spare * 0.8, l2 = (landscape ? 361 : 416) + spare
        // In landscape the pause button and No JIT label take the top right corner, and the closed Duo's camera the left.
        let meetsCorner = landscape && foot - (l2 + 27.5) * u < 88
        let shoulders = meetsCorner ? max(64, (72 - margin) / u + 60) : 64
        put("l1", "r1", x: shoulders, y: l1, CGSize(width: 120, height: 38), touch: CGSize(width: 120, height: 55))
        put("l2", "r2", x: shoulders, y: l2, CGSize(width: 120, height: 46), touch: CGSize(width: 120, height: 55))
        put("select", "start", x: min(middle - 28, landscape ? 290 : 170), y: landscape ? 34 : l1 + 20,
            CGSize(width: 46, height: 26), touch: square(55))

        // Analog Stick Size grows the sticks until one meets a neighbour or its badge meets the edge.
        let stick = landscape ? CGPoint(x: 188, y: 83) : CGPoint(x: 86, y: 82)
        let centre = CGPoint(x: margin + stick.x * u, y: foot - stick.y * u)
        var room = size.height - centre.y - 18 * u
        let others = PadLayoutSnapshot(portrait: positions, landscape: positions, perButtonPortrait: [:], perButtonLandscape: [:], controlVisibility: [:])
            .controlGeometries(size: size, landscape: landscape, analogStickScale: 1)
            .filter { !isStick($0.id) }
        for frame in others.map(\.hitFrame) {
            for x in [centre.x, size.width - centre.x] {
                room = min(room, hypot(max(frame.minX - x, x - frame.maxX, 0), max(frame.minY - centre.y, centre.y - frame.maxY, 0)))
            }
        }
        let diameter = square(min(126, 2 * room / u / stickScale))
        put("lstick", "rstick", x: stick.x, y: stick.y, diameter, touch: diameter)

        let extras: [(id: String, x: CGFloat, y: CGFloat)] = landscape
            ? [("l3", 218, 177), ("r3", 218, 177), ("pressure", 218, 233)]
            : middle >= 211
            ? [("l3", 183, 82), ("r3", 183, 82), ("pressure", 183, 138)]
            : [("l3", middle, 162), ("r3", middle, 106), ("pressure", middle, 50)]
        for extra in extras { put(extra.id, x: extra.x, y: extra.y, square(36), touch: square(55)) }

        // Shortcut buttons go in a row between the shoulders, on a narrow pad three there and three up the middle.
        // In landscape the row stays under the editor's bar.
        let gap = 2 * (middle - shoulders - 60)
        let row = landscape || gap >= 240 ? PadShortcut.allCases.count : 3
        let cell = min(46, gap / CGFloat(row))
        for (index, shortcut) in PadShortcut.allCases.enumerated() {
            if index < row {
                put(shortcut.id, x: middle + (CGFloat(index) - CGFloat(row - 1) / 2) * cell, y: landscape ? (foot - 138) / u : (l1 + l2 + 75) / 2,
                    square(min(36, cell)), touch: CGSize(width: cell, height: landscape ? 44 : l2 - l1 - 20))
            } else {
                put(shortcut.id, x: middle, y: 50 + 56 * CGFloat(index - row), square(36), touch: square(55))
            }
        }
    }
}

extension PadLayoutSnapshot {
    /// True while the orientation has no rows but those of extra buttons, so it plays the built-in pad for the area it is drawn in.
    func isDefault(landscape isLandscape: Bool) -> Bool {
        (isLandscape ? landscape : portrait).keys.allSatisfy(PadLayoutStore.isExtra) && (isLandscape ? perButtonLandscape : perButtonPortrait).isEmpty
    }

    func filled(_ rows: [String: PadGroupPosition], landscape isLandscape: Bool) -> PadLayoutSnapshot {
        guard isDefault(landscape: isLandscape) else { return self }
        var s = self
        if isLandscape {
            s.landscape = rows.merging(landscape) { _, own in own }
        } else {
            s.portrait = rows.merging(portrait) { _, own in own }
        }
        return s
    }

    /// A layout that only holds the one default earlier builds saved as rows follows the built-in pad. Others keep it.
    func upgraded() -> PadLayoutSnapshot {
        let portraitRows = PadLayoutStore.oldPortrait, landscapeRows = PadLayoutStore.oldLandscape
        func untouched(_ rows: [String: PadGroupPosition]?, _ old: [String: PadGroupPosition]) -> Bool {
            (rows ?? [:]).allSatisfy { row in PadLayoutStore.isExtra(row.key) || old[row.key].map(row.value.isNear) ?? false }
        }
        func extras(_ rows: [String: PadGroupPosition], _ old: [String: PadGroupPosition]) -> [String: PadGroupPosition] {
            rows.filter { PadLayoutStore.isExtra($0.key) && !(old[$0.key].map($0.value.isNear) ?? false) }
        }
        if untouched(portrait, portraitRows), untouched(landscape, landscapeRows), untouched(book, landscapeRows),
           perButtonPortrait.isEmpty, perButtonLandscape.isEmpty, perButtonBook?.isEmpty ?? true,
           (PadLayoutStore.perButtonIDs + PadLayoutStore.groupIDs).allSatisfy({
               PadLayoutStore.isExtra($0) || isControlVisible($0) != PadLayoutStore.hiddenByDefault.contains($0)
           }) {
            var s = self
            s.portrait = extras(portrait, portraitRows)
            s.landscape = extras(landscape, landscapeRows)
            s.book = book.map { extras($0, landscapeRows) }.flatMap { $0.isEmpty ? nil : $0 }
            s.perButtonBook = nil
            return s
        }
        var s = self
        if !isDefault(landscape: false) { s.portrait.merge(portraitRows) { row, _ in row } }
        if !isDefault(landscape: true) { s.landscape.merge(landscapeRows) { row, _ in row } }
        if !(book ?? [:]).keys.allSatisfy(PadLayoutStore.isExtra) || !(perButtonBook ?? [:]).isEmpty { s.book = (book ?? landscape).merging(landscapeRows) { row, _ in row } }
        return s
    }
}
