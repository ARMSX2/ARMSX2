// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

import java.io.IOException;
import java.io.OutputStream;
import org.jetbrains.skia.BlendMode;
import org.jetbrains.skia.ColorAlphaType;
import org.jetbrains.skia.ColorSpace;
import org.jetbrains.skia.ColorType;
import org.jetbrains.skia.Data;
import org.jetbrains.skia.EncodedImageFormat;
import org.jetbrains.skia.FilterMipmap;
import org.jetbrains.skia.FilterMode;
import org.jetbrains.skia.ImageInfo;
import org.jetbrains.skia.MipmapMode;
import org.jetbrains.skia.PixelGeometry;
import org.jetbrains.skia.SurfaceProps;

/** A picture in memory, held by Skia as Compose holds its own. */
public final class Bitmap {
	public enum Config { ALPHA_8, RGB_565, ARGB_4444, ARGB_8888, RGBA_F16, HARDWARE, RGBA_1010102 }
	public enum CompressFormat { JPEG, PNG, WEBP, WEBP_LOSSY, WEBP_LOSSLESS }

	public final org.jetbrains.skia.Bitmap skia;
	private boolean recycled;

	public Bitmap(org.jetbrains.skia.Bitmap b) { skia = b; }

	private static org.jetbrains.skia.Bitmap alloc(int w, int h) {
		if (w <= 0 || h <= 0) throw new IllegalArgumentException("width and height must be > 0");
		org.jetbrains.skia.Bitmap b = new org.jetbrains.skia.Bitmap();
		b.allocPixels(new ImageInfo(w, h, ColorType.Companion.getN32(), ColorAlphaType.PREMUL, ColorSpace.Companion.getSRGB()));
		b.erase(0);
		return b;
	}
	public static Bitmap createBitmap(int w, int h, Config c) { return new Bitmap(alloc(w, h)); }
	public static Bitmap createBitmap(int[] pixels, int w, int h, Config c) { Bitmap b = createBitmap(w, h, c); b.setPixels(pixels, 0, w, 0, 0, w, h); return b; }
	public static Bitmap createBitmap(int[] pixels, int offset, int stride, int w, int h, Config c) { Bitmap b = createBitmap(w, h, c); b.setPixels(pixels, offset, stride, 0, 0, w, h); return b; }
	public static Bitmap createBitmap(Bitmap src) { return src; }
	public static Bitmap createBitmap(Bitmap src, int x, int y, int w, int h) { return draw(src, new org.jetbrains.skia.Rect(x, y, x + w, y + h), w, h, false); }
	public static Bitmap createBitmap(Bitmap src, int x, int y, int w, int h, Matrix m, boolean filter) {
		return draw(src, new org.jetbrains.skia.Rect(x, y, x + w, y + h), Math.max(1, Math.round(w * Math.abs(m.sx))), Math.max(1, Math.round(h * Math.abs(m.sy))), filter);
	}
	public static Bitmap createScaledBitmap(Bitmap src, int w, int h, boolean filter) {
		return w == src.getWidth() && h == src.getHeight() ? src : draw(src, new org.jetbrains.skia.Rect(0, 0, src.getWidth(), src.getHeight()), w, h, filter);
	}

	private static Bitmap draw(Bitmap src, org.jetbrains.skia.Rect from, int w, int h, boolean filter) {
		Bitmap out = new Bitmap(alloc(w, h));
		try (org.jetbrains.skia.Image image = org.jetbrains.skia.Image.Companion.makeFromBitmap(src.skia);
			org.jetbrains.skia.Canvas canvas = new org.jetbrains.skia.Canvas(out.skia, new SurfaceProps(false, PixelGeometry.UNKNOWN))) {
			canvas.drawImageRect(image, from, new org.jetbrains.skia.Rect(0, 0, w, h),
				filter ? new FilterMipmap(FilterMode.LINEAR, MipmapMode.LINEAR) : new FilterMipmap(FilterMode.NEAREST, MipmapMode.NONE), null, true);
		}
		return out;
	}

	public int getWidth() { return skia.getWidth(); }
	public int getHeight() { return skia.getHeight(); }
	public Config getConfig() { return Config.ARGB_8888; }
	public boolean hasAlpha() { return true; }
	public boolean isMutable() { return true; }
	public boolean isRecycled() { return recycled; }
	/** The pixels go when nothing refers to the picture any more: a page may still be drawing it. */
	public void recycle() { recycled = true; }
	public int getByteCount() { return getWidth() * getHeight() * 4; }
	public int getAllocationByteCount() { return getByteCount(); }
	public int getRowBytes() { return getWidth() * 4; }
	public void eraseColor(int c) { skia.erase(c); }
	public Bitmap copy(Config c, boolean mutable) { return draw(this, new org.jetbrains.skia.Rect(0, 0, getWidth(), getHeight()), getWidth(), getHeight(), false); }
	public int getPixel(int x, int y) { return skia.getColor(x, y); }
	public void setPixel(int x, int y, int c) { setPixels(new int[] {c}, 0, 1, x, y, 1, 1); }

	public void getPixels(int[] out, int offset, int stride, int x, int y, int w, int h) {
		byte[] b = skia.readPixels(info(w, h), w * 4, x, y);
		for (int j = 0, i = 0; j < h; j++) for (int k = 0; k < w; k++, i += 4)
			out[offset + j * stride + k] = (b[i + 3] & 255) << 24 | (b[i + 2] & 255) << 16 | (b[i + 1] & 255) << 8 | b[i] & 255;
	}
	public void setPixels(int[] in, int offset, int stride, int x, int y, int w, int h) {
		byte[] b = new byte[w * h * 4];
		for (int j = 0, i = 0; j < h; j++) for (int k = 0; k < w; k++, i += 4) {
			int c = in[offset + j * stride + k];
			b[i] = (byte) c; b[i + 1] = (byte) (c >> 8); b[i + 2] = (byte) (c >> 16); b[i + 3] = (byte) (c >>> 24);
		}
		try (org.jetbrains.skia.Image image = org.jetbrains.skia.Image.Companion.makeRaster(info(w, h), b, w * 4);
			org.jetbrains.skia.Canvas canvas = new org.jetbrains.skia.Canvas(skia, new SurfaceProps(false, PixelGeometry.UNKNOWN)); org.jetbrains.skia.Paint p = new org.jetbrains.skia.Paint()) {
			p.setBlendMode(BlendMode.SRC);
			canvas.drawImage(image, x, y, p);
		}
		skia.notifyPixelsChanged();
	}
	public void copyPixelsToBuffer(java.nio.Buffer out) {
		((java.nio.ByteBuffer) out).put(skia.readPixels(new ImageInfo(getWidth(), getHeight(), ColorType.RGBA_8888, ColorAlphaType.PREMUL, ColorSpace.Companion.getSRGB()), getRowBytes(), 0, 0));
	}
	private static ImageInfo info(int w, int h) { return new ImageInfo(w, h, ColorType.BGRA_8888, ColorAlphaType.UNPREMUL, ColorSpace.Companion.getSRGB()); }

	public static final android.os.Parcelable.Creator<Bitmap> CREATOR = null;
	public void writeToParcel(android.os.Parcel p, int flags) { }

	public boolean compress(CompressFormat f, int quality, OutputStream out) {
		EncodedImageFormat to = f == CompressFormat.PNG ? EncodedImageFormat.PNG : f == CompressFormat.JPEG ? EncodedImageFormat.JPEG : EncodedImageFormat.WEBP;
		try (org.jetbrains.skia.Image image = org.jetbrains.skia.Image.Companion.makeFromBitmap(skia); Data d = image.encodeToData(to, quality, 4)) {
			if (d == null) return false;
			out.write(d.getBytes());
			return true;
		} catch (IOException e) {
			return false;
		}
	}
}
