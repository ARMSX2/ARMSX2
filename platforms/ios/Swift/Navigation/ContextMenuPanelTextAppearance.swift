// SPDX-License-Identifier: GPL-3.0+
import SwiftUI

/// Dark command decks share the context menu's surface palette,
/// not the text colours chosen for the dynamic background beneath the deck.
private struct ContextMenuPanelTextAppearance: ViewModifier {
    @Environment(\.controllerTextAppearance) private var inheritedAppearance
    let text: Color?
    let focusedText: Color?
    @Environment(\.uiContextMenuColour) private var menuText
    @Environment(\.uiContextMenuSecondaryColour) private var menuSecondaryText
    @Environment(\.uiContextMenuFocusedColour) private var menuFocusedText

    func body(content: Content) -> some View {
        let primary = text ?? menuText
        let secondary = text?.opacity(0.72) ?? menuSecondaryText
        var appearance = inheritedAppearance
        appearance.normalColor = primary
        appearance.titleColor = primary
        appearance.contentColor = primary
        appearance.secondaryColor = secondary
        appearance.unselectedColor = secondary
        appearance.focusedColor = focusedText ?? text ?? menuFocusedText
        return content
            .environment(\.controllerTextAppearance, appearance)
            .environment(\.uiTitleTextColour, primary)
            .environment(\.uiTabTitleColour, primary)
            .environment(\.uiContentTextColour, primary)
            .environment(\.uiSecondaryTextColour, secondary)
            .environment(\.panelSmallPrintStyle, AnyShapeStyle(secondary))
            .foregroundStyle(primary, secondary)
    }
}

extension View {
    func contextMenuPanelTextAppearance(text: Color? = nil, focusedText: Color? = nil) -> some View {
        modifier(ContextMenuPanelTextAppearance(text: text, focusedText: focusedText))
    }
}
