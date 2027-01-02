// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

/** Scale and offset only, which is what the app asks of it. */
public class Matrix {
	public float sx = 1f, sy = 1f, tx, ty;
	public Matrix() { }
	public Matrix(Matrix m) { if (m != null) { sx = m.sx; sy = m.sy; tx = m.tx; ty = m.ty; } }
	public void reset() { sx = sy = 1f; tx = ty = 0f; }
	public void setScale(float x, float y) { sx = x; sy = y; tx = ty = 0f; }
	public void setScale(float x, float y, float px, float py) { sx = x; sy = y; tx = px - x * px; ty = py - y * py; }
	public boolean preScale(float x, float y) { sx *= x; sy *= y; return true; }
	public boolean preTranslate(float x, float y) { tx += sx * x; ty += sy * y; return true; }
	public boolean postScale(float x, float y) { sx *= x; sy *= y; tx *= x; ty *= y; return true; }
	public void setTranslate(float x, float y) { reset(); tx = x; ty = y; }
	public boolean postTranslate(float x, float y) { tx += x; ty += y; return true; }
}
