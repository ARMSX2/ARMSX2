// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

public final class Typeface {
	public static final int NORMAL = 0, BOLD = 1, ITALIC = 2, BOLD_ITALIC = 3;
	public static final Typeface DEFAULT = create("Roboto", NORMAL);
	public final org.jetbrains.skia.Typeface face;
	public final int style;

	private Typeface(String family, int style) {
		this.face = com.armsx2.linux.PanelCanvasKt.panelFace(family);
		this.style = style;
	}

	public static Typeface create(String name, int style) {
		return new Typeface(name == null || name.startsWith("sans-serif") ? "Roboto" : name, style);
	}
}
