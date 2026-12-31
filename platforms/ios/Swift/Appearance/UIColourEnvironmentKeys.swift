// UIColourEnvironmentKeys.swift — interface colour environment values and label styles
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

private struct UIAccentColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.blue
}

private struct UISecondaryTextColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.secondary
}

private struct UITitleTextColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UIContentTextColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UITabTitleColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UITabSubtitleColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.secondary
}

private struct UIBottomTabBarColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.blue
}

private struct UIBottomTabBarUnselectedColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.secondary
}

private struct UICardTitleColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UICardSubtitleColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.secondary
}

private struct UIContextMenuColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UIContextMenuSecondaryColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.secondary
}

private struct UIContextMenuFocusedColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UIImportActionColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.primary
}

private struct UIToolbarColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.blue
}

private struct UICriticalTextColourEnvironmentKey: EnvironmentKey {
    static let defaultValue = Color.red
}

extension EnvironmentValues {
    var uiAccentColour: Color {
        get { self[UIAccentColourEnvironmentKey.self] }
        set { self[UIAccentColourEnvironmentKey.self] = newValue }
    }

    var uiSecondaryTextColour: Color {
        get { self[UISecondaryTextColourEnvironmentKey.self] }
        set { self[UISecondaryTextColourEnvironmentKey.self] = newValue }
    }

    var uiTitleTextColour: Color {
        get { self[UITitleTextColourEnvironmentKey.self] }
        set { self[UITitleTextColourEnvironmentKey.self] = newValue }
    }

    var uiContentTextColour: Color {
        get { self[UIContentTextColourEnvironmentKey.self] }
        set { self[UIContentTextColourEnvironmentKey.self] = newValue }
    }

    var uiTabTitleColour: Color {
        get { self[UITabTitleColourEnvironmentKey.self] }
        set { self[UITabTitleColourEnvironmentKey.self] = newValue }
    }

    var uiTabSubtitleColour: Color {
        get { self[UITabSubtitleColourEnvironmentKey.self] }
        set { self[UITabSubtitleColourEnvironmentKey.self] = newValue }
    }

    var uiBottomTabBarColour: Color {
        get { self[UIBottomTabBarColourEnvironmentKey.self] }
        set { self[UIBottomTabBarColourEnvironmentKey.self] = newValue }
    }

    var uiBottomTabBarUnselectedColour: Color {
        get { self[UIBottomTabBarUnselectedColourEnvironmentKey.self] }
        set { self[UIBottomTabBarUnselectedColourEnvironmentKey.self] = newValue }
    }

    var uiCardTitleColour: Color {
        get { self[UICardTitleColourEnvironmentKey.self] }
        set { self[UICardTitleColourEnvironmentKey.self] = newValue }
    }

    var uiCardSubtitleColour: Color {
        get { self[UICardSubtitleColourEnvironmentKey.self] }
        set { self[UICardSubtitleColourEnvironmentKey.self] = newValue }
    }

    var uiContextMenuColour: Color {
        get { self[UIContextMenuColourEnvironmentKey.self] }
        set { self[UIContextMenuColourEnvironmentKey.self] = newValue }
    }

    var uiContextMenuSecondaryColour: Color {
        get { self[UIContextMenuSecondaryColourEnvironmentKey.self] }
        set { self[UIContextMenuSecondaryColourEnvironmentKey.self] = newValue }
    }

    var uiContextMenuFocusedColour: Color {
        get { self[UIContextMenuFocusedColourEnvironmentKey.self] }
        set { self[UIContextMenuFocusedColourEnvironmentKey.self] = newValue }
    }

    var uiImportActionColour: Color {
        get { self[UIImportActionColourEnvironmentKey.self] }
        set { self[UIImportActionColourEnvironmentKey.self] = newValue }
    }

    var uiToolbarColour: Color {
        get { self[UIToolbarColourEnvironmentKey.self] }
        set { self[UIToolbarColourEnvironmentKey.self] = newValue }
    }

    var uiCriticalTextColour: Color {
        get { self[UICriticalTextColourEnvironmentKey.self] }
        set { self[UICriticalTextColourEnvironmentKey.self] = newValue }
    }
}

/// Preserves the master UI's semantic split: label copy inherits its normal
/// primary/secondary colour while symbols use the active theme accent.
struct UIAccentIconLabelStyle: LabelStyle {
    @Environment(\.uiAccentColour) private var accentColour

    func makeBody(configuration: Configuration) -> some View {
        HStack(spacing: 8) {
            configuration.icon
                .symbolRenderingMode(.monochrome)
                .foregroundStyle(accentColour)
            configuration.title
        }
    }
}

private struct UICriticalForegroundStyleModifier: ViewModifier {
    @Environment(\.uiCriticalTextColour) private var criticalTextColour

    func body(content: Content) -> some View {
        content.foregroundStyle(criticalTextColour)
    }
}

extension View {
    /// Keeps destructive, error, and other critical labels independent from
    /// the user's ordinary and secondary text palettes.
    func uiCriticalForegroundStyle() -> some View {
        modifier(UICriticalForegroundStyleModifier())
    }
}

private struct PanelSmallPrintStyleKey: EnvironmentKey {
    static let defaultValue = AnyShapeStyle(.secondary)
}

extension EnvironmentValues {
    /// The colour of small print: the system's grey, but on a panel's glass one that is less faint.
    var panelSmallPrintStyle: AnyShapeStyle {
        get { self[PanelSmallPrintStyleKey.self] }
        set { self[PanelSmallPrintStyleKey.self] = newValue }
    }
}

private struct PanelSmallPrint: ViewModifier {
    @Environment(\.panelSmallPrintStyle) private var style

    func body(content: Content) -> some View { content.foregroundStyle(style) }
}

extension View {
    func panelSmallPrint() -> some View { modifier(PanelSmallPrint()) }
}

private struct UISecondaryForegroundStyleModifier: ViewModifier {
    let color: Color?

    func body(content: Content) -> some View {
        // One view identity across system and palette colours: a conditional
        // branch here replaced RootView's subtree, and the retiring branch's
        // cleanup then stopped controller delivery with the menu still up.
        content.foregroundColor(color)
    }
}

extension View {
    /// Colours interface labels and symbols that do not own an accent or
    /// controller-focus style. Keeping this optional preserves system defaults
    /// when Secondary Text Colour is disabled.
    func uiSecondaryForegroundStyle(_ color: Color?) -> some View {
        modifier(UISecondaryForegroundStyleModifier(color: color))
    }
}

extension EnvironmentValues {
    /// Increase Contrast and Reduce Transparency darken the glass and the background, so a light theme's
    /// dark text can't be read there.
    var isBackgroundDarkened: Bool { accessibilityReduceTransparency || colorSchemeContrast == .increased }
}

/// Black or white, whichever reads better on the accent.
func onAccent(_ accent: Color) -> Color {
    var red: CGFloat = 0, green: CGFloat = 0, blue: CGFloat = 0, alpha: CGFloat = 0
    UIColor(accent).getRed(&red, green: &green, blue: &blue, alpha: &alpha)
    func linear(_ value: CGFloat) -> CGFloat {
        value <= 0.03928 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4)
    }
    let luminance = 0.2126 * linear(red) + 0.7152 * linear(green) + 0.0722 * linear(blue)
    return (luminance + 0.05) / 0.05 >= 1.05 / (luminance + 0.05) ? .black : .white
}

private struct OnAccentText: ViewModifier {
    @Environment(\.uiAccentColour) private var accent

    // The app's own label style gives every icon the accent, which is invisible here.
    func body(content: Content) -> some View { content.labelStyle(.titleAndIcon).foregroundStyle(onAccent(accent)) }
}

extension View {
    /// For the words and icon of a button filled with the accent.
    func onAccentText() -> some View { modifier(OnAccentText()) }
}

private struct CriticalRowText: ViewModifier {
    let isIcon: Bool
    @Environment(\.uiContentTextColour) private var text
    @Environment(\.usesPerGamePanelRows) private var isInPanel
    @Environment(\.accessibilityReduceTransparency) private var reduceTransparency

    func body(content: Content) -> some View {
        let appearance = SettingsStore.shared.appearance
        let isAmongDarkText = onAccent(text) == .white
        // Red words are lost on bright glass: panels, a light theme's sheets, and themes with bright colours on dark.
        let isReadable = !isInPanel && (reduceTransparency || appearance.darkSettingsRows
            || !appearance.controllerEffectiveThemePreset.hasBrightColoursOnDark && (isAmongDarkText || !appearance.usesDarkText))
        let isRed = isIcon || isReadable
        content
            .foregroundStyle(!isRed ? text : isAmongDarkText ? appearance.controllerCriticalTextColor : appearance.criticalRowColor)
            .brightness(isRed && isAmongDarkText ? -0.25 : 0)
            .shadow(color: .black.opacity(isRed && !isAmongDarkText ? 0.7 : 0), radius: 3)
    }
}

extension View {
    /// For the words of a row that resets or deletes: red where that reads, or else like the rows around it.
    func criticalRowText() -> some View { modifier(CriticalRowText(isIcon: false)) }

    /// The icon of such a row is always red.
    func criticalRowIcon() -> some View { modifier(CriticalRowText(isIcon: true)) }
}
