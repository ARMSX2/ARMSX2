// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.compose.ui.input.pointer;

/**
 * Compose asks for the text cursor even on a touchscreen. SDL owns the pointer here.
 * Keep the distinct icons without initializing java.awt.Toolkit on handhelds.
 */
public final class PointerIcon_desktopKt {
    private enum Icon implements PointerIcon { DEFAULT, CROSSHAIR, TEXT, HAND }

    public static PointerIcon getPointerIconDefault() { return Icon.DEFAULT; }
    public static PointerIcon getPointerIconCrosshair() { return Icon.CROSSHAIR; }
    public static PointerIcon getPointerIconText() { return Icon.TEXT; }
    public static PointerIcon getPointerIconHand() { return Icon.HAND; }
    public static PointerIcon PointerIcon(java.awt.Cursor cursor) { return Icon.DEFAULT; }
}
