// PS2Keyboard.swift — the on-screen keyboard PS2 Mode types with
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// Letters, capitals, accents and symbols in rows of ten, with a last row of wide keys.
@MainActor
final class PS2Keyboard {
    enum Key: Equatable {
        case letter(Character), shift, symbols, accents, space, erase, done
    }

    private enum Page { case letters, symbols, accents }

    static let limit = 256
    let title: String
    let isSecret: Bool
    private(set) var text: String
    private(set) var row = 1, column = 0
    private(set) var isShifted = false
    private var page = Page.letters
    private let done: @MainActor (String) -> Void

    init(title: String, text: String, isSecret: Bool = false, done: @escaping @MainActor (String) -> Void) {
        (self.title, self.text, self.isSecret, self.done) = (title, text, isSecret, done)
    }

    var rows: [[Key]] {
        let lines = switch page {
        case .letters: ["1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm,.'"]
        case .symbols: ["1234567890", "!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/?"]
        case .accents: ["àáâãäåæçèé", "êëìíîïñòóô", "õöøœùúûüýÿ", "ßğışčřšžłż"]
        }
        let letters = lines.map { line in
            line.map { Key.letter(isShifted ? Character($0.uppercased().prefix(1).description) : $0) }
        }
        return letters + [[.shift, .symbols, .accents, .space, .erase, .done]]
    }

    /// Moves the cursor, round the ends of a row; false when it stays.
    func move(_ dx: Int, _ dy: Int) -> Bool {
        let rows = rows, before = (row, column)
        if dy != 0 {
            let next = min(max(row + dy, 0), rows.count - 1)
            column = min(column * rows[next].count / rows[row].count, rows[next].count - 1)
            row = next
        } else {
            column = (column + dx + rows[row].count) % rows[row].count
        }
        return before != (row, column)
    }

    func focus(_ row: Int, _ column: Int) {
        guard rows.indices.contains(row), rows[row].indices.contains(column) else { return }
        (self.row, self.column) = (row, column)
    }

    var isOnDone: Bool { rows[row][column] == .done }

    func finish() { done(text) }

    /// Presses the key the cursor is on.
    func press() {
        switch rows[row][column] {
        case .letter(let letter):
            if text.count < Self.limit { text.append(letter) }
            if isShifted, page == .letters { isShifted = false }
        case .shift: isShifted.toggle()
        case .symbols: page = page == .symbols ? .letters : .symbols
        case .accents: page = page == .accents ? .letters : .accents
        case .space: if text.count < Self.limit { text.append(" ") }
        case .erase: _ = erase()
        case .done: finish()
        }
    }

    func erase() -> Bool { text.popLast() != nil }
}
#endif
