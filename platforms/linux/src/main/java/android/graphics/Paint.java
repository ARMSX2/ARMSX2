// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

import com.armsx2.linux.PanelCanvasKt;
import org.jetbrains.skia.Font;
import org.jetbrains.skia.PaintMode;
import org.jetbrains.skia.PaintStrokeCap;
import org.jetbrains.skia.PaintStrokeJoin;

/** The panel measures and draws text with the same Skia font. */
public class Paint {
	public static class FontMetricsInt {
		public int top, ascent, descent, bottom, leading;
	}
	public enum Style { FILL, STROKE, FILL_AND_STROKE }
	public enum Cap { BUTT, ROUND, SQUARE }
	public enum Join { MITER, ROUND, BEVEL }
	public enum Align { LEFT, CENTER, RIGHT }
	public static final int ANTI_ALIAS_FLAG = 1, FILTER_BITMAP_FLAG = 2;

	public final org.jetbrains.skia.Paint brush;
	private int flags;
	private Align align = Align.LEFT;
	private float size = 16f;
	private Typeface face;
	private Font font;
	private ColorFilter filter;
	private Shader shader;

	public Paint() { this(0); }
	public Paint(int flags) {
		brush = new org.jetbrains.skia.Paint();
		setFlags(flags);
	}
	public Paint(Paint other) {
		brush = other.brush.makeClone();
		flags = other.flags;
		align = other.align;
		size = other.size;
		face = other.face;
		filter = other.filter;
		shader = other.shader;
	}

	public int getFlags() { return flags; }
	public void setFlags(int value) { flags = value; brush.setAntiAlias((flags & ANTI_ALIAS_FLAG) != 0); }
	public boolean isAntiAlias() { return brush.isAntiAlias(); }
	public void setAntiAlias(boolean on) { setFlags(on ? flags | ANTI_ALIAS_FLAG : flags & ~ANTI_ALIAS_FLAG); }
	public int getColor() { return brush.getColor(); }
	public void setColor(int color) { brush.setColor(color); }
	public int getAlpha() { return brush.getAlpha(); }
	public void setAlpha(int alpha) { brush.setAlpha(alpha); }
	public Style getStyle() { return Style.values()[brush.getMode().ordinal()]; }
	public void setStyle(Style s) {
		brush.setMode(s == Style.FILL ? PaintMode.FILL : s == Style.STROKE ? PaintMode.STROKE : PaintMode.STROKE_AND_FILL);
	}
	public Cap getStrokeCap() { return Cap.valueOf(brush.getStrokeCap().name()); }
	public void setStrokeCap(Cap cap) { brush.setStrokeCap(PaintStrokeCap.valueOf(cap.name())); }
	public Join getStrokeJoin() { return Join.valueOf(brush.getStrokeJoin().name()); }
	public void setStrokeJoin(Join join) { brush.setStrokeJoin(PaintStrokeJoin.valueOf(join.name())); }
	public float getStrokeWidth() { return brush.getStrokeWidth(); }
	public void setStrokeWidth(float value) { brush.setStrokeWidth(value); }
	public ColorFilter getColorFilter() { return filter; }
	public ColorFilter setColorFilter(ColorFilter value) {
		PanelGraphicsKt.applyTint(brush, value);
		return filter = value;
	}
	public Shader getShader() { return shader; }
	public Shader setShader(Shader value) {
		PanelGraphicsKt.applyShader(brush, value);
		return shader = value;
	}
	public Align getTextAlign() { return align; }
	public void setTextAlign(Align align) { this.align = align; }
	public float getTextSize() { return size; }
	public void setTextSize(float value) {
		size = value;
		if (font != null) font.setSize(size);
	}
	public Typeface getTypeface() { return face; }
	public Typeface setTypeface(Typeface value) {
		if (face != value) {
			face = value;
			if (font != null) PanelCanvasKt.setPanelFace(font, face);
		}
		return face;
	}
	public Font getFont() {
		if (font == null) {
			font = new Font();
			PanelCanvasKt.setPanelFace(font, face);
			font.setSize(size);
		}
		return font;
	}
	public float measureText(String text) { return getFont().measureTextWidth(text); }
}
