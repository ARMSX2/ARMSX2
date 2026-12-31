// PadClearSpot.swift — free places on the pad, for extra buttons and messages
// SPDX-License-Identifier: GPL-3.0+

import CoreGraphics

/// The centre nearest `wanted` where a box of `size` stays in `area` and off every `taken` frame, or nil.
func padClearSpot(near wanted: CGPoint, size: CGSize, in area: CGRect, taken: [CGRect]) -> CGPoint? {
    guard size.width <= area.width, size.height <= area.height else { return nil }
    let room = area.insetBy(dx: size.width / 2, dy: size.height / 2)
    func isFree(_ p: CGPoint) -> Bool {
        let frame = CGRect(x: p.x - size.width / 2, y: p.y - size.height / 2, width: size.width, height: size.height).insetBy(dx: 1, dy: 1)
        return !taken.contains(where: frame.intersects)
    }
    let start = CGPoint(x: min(max(wanted.x, room.minX), room.maxX), y: min(max(wanted.y, room.minY), room.maxY))
    if isFree(start) { return start }
    var best: (spot: CGPoint, distance: CGFloat)?
    for x in stride(from: room.minX, through: room.maxX, by: 4) {
        for y in stride(from: room.minY, through: room.maxY, by: 4) {
            let spot = CGPoint(x: x, y: y), distance = hypot(x - wanted.x, y - wanted.y)
            if distance < best?.distance ?? .infinity, isFree(spot) { best = (spot, distance) }
        }
    }
    return best?.spot
}

/// What a full skin puts in fixed places, in the points of the deck that holds the extra buttons.
struct PadFixedAreas: Equatable {
    var controls: [CGRect]
    var screen: CGRect?
}

extension PadLayoutSnapshot {
    func unplacedExtras(landscape isLandscape: Bool) -> Set<String> {
        Set(groupIDs.filter { PadLayoutStore.isExtra($0) && (isLandscape ? landscape : portrait)[$0] == nil })
    }

    /// On a full skin, an extra button that was never placed goes to the free spot nearest its usual one.
    /// The Duo's fit gives those a row too, so it passes them in `unplaced`.
    func placingExtras(size: CGSize, landscape isLandscape: Bool, around fixed: PadFixedAreas, unplaced: Set<String> = []) -> PadLayoutSnapshot {
        guard size.width > 0, size.height > 0 else { return self }
        let area = CGRect(origin: .zero, size: size), screen = [fixed.screen].compactMap { $0 }
        let unplaced = unplaced.union(unplacedExtras(landscape: isLandscape))
        let extras = controlGeometries(size: size, landscape: isLandscape, analogStickScale: 1).filter { PadLayoutStore.isExtra($0.id) }
        var taken = fixed.controls + extras.filter { !unplaced.contains($0.id) }.map(\.hitFrame)
        if isLandscape { taken.append(PadLayoutMetrics.landscapeBar(width: size.width)) }
        var placed = self
        for extra in extras where unplaced.contains(extra.id) {
            let small = min(1, PadLayoutMetrics.smallestTouchLength / extra.hitSize.width)
            // With no room its touch area gives way first, then the picture.
            for (shrink, blocked) in [(1, taken + screen), (small, taken + screen), (small, taken)] {
                let hit = CGSize(width: extra.hitSize.width * shrink, height: extra.hitSize.height * shrink)
                guard let spot = padClearSpot(near: extra.center, size: hit, in: area, taken: blocked) else { continue }
                var p = position(for: extra.id, landscape: isLandscape)
                p.x = spot.x / size.width
                p.y = spot.y / size.height
                p.hitScaleX *= shrink
                p.hitScaleY *= shrink
                if isLandscape { placed.landscape[extra.id] = p } else { placed.portrait[extra.id] = p }
                taken.append(CGRect(x: spot.x - hit.width / 2, y: spot.y - hit.height / 2, width: hit.width, height: hit.height))
                break
            }
        }
        return placed
    }

    /// The same for the Duo's portrait deck, in the rows that `fit` then fits to it.
    func placingExtras(before fit: PadPortraitFit, size: CGSize, around fixed: PadFixedAreas, analogStickScale: CGFloat) -> PadLayoutSnapshot {
        let unplaced = unplacedExtras(landscape: false)
        let fitted = fittedToPortraitDeck(fit, size: size, analogStickScale: analogStickScale)
        let clear = fitted.placingExtras(size: size, landscape: false, around: fixed, unplaced: unplaced)
        var placed = self
        for id in unplaced {
            guard let old = fitted.portrait[id], let new = clear.portrait[id], new != old else { continue }
            var p = position(for: id, landscape: false)
            p.x = new.x
            p.y = fit.storedY(new.y)
            p.hitScaleX *= new.hitScaleX / old.hitScaleX
            p.hitScaleY *= new.hitScaleY / old.hitScaleY
            placed.portrait[id] = p
        }
        return placed
    }
}
