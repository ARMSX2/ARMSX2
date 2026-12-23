// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

import java.io.*;
import java.nio.file.Files;
import java.nio.file.Path;
import org.jetbrains.skia.*;

public class BitmapFactory {
	public static class Options {
		public boolean inJustDecodeBounds, inMutable, inScaled = true, inPremultiplied = true;
		public int inSampleSize, outWidth = -1, outHeight = -1, inDensity, inTargetDensity;
		public Bitmap.Config inPreferredConfig = Bitmap.Config.ARGB_8888;
		public Bitmap inBitmap;
		public String outMimeType;
	}

	public static Bitmap decodeByteArray(byte[] b, int off, int len) { return decodeByteArray(b, off, len, null); }
	public static Bitmap decodeByteArray(byte[] b, int off, int len, Options o) {
		byte[] data = off == 0 && len == b.length ? b : java.util.Arrays.copyOfRange(b, off, off + len);
		try (Data d = Data.Companion.makeFromBytes(data, 0, data.length); Codec codec = Codec.Companion.makeFromData(d)) {
			int w = codec.getWidth(), h = codec.getHeight();
			if (o != null) { o.outWidth = w; o.outHeight = h; o.outMimeType = "image/" + codec.getEncodedImageFormat().name().toLowerCase(); }
			if (o != null && o.inJustDecodeBounds) return null;
			Bitmap full = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
			codec.readPixels(full.skia);
			int s = o == null ? 1 : Math.max(1, Integer.highestOneBit(o.inSampleSize));
			return s == 1 ? full : Bitmap.createScaledBitmap(full, Math.max(1, w / s), Math.max(1, h / s), true);
		} catch (Exception e) {
			return null; // Not a picture Skia knows: Android's decoder says so with null too.
		}
	}
	public static Bitmap decodeFile(String path) { return decodeFile(path, null); }
	public static Bitmap decodeFile(String path, Options o) {
		try { byte[] b = Files.readAllBytes(Path.of(path)); return decodeByteArray(b, 0, b.length, o); } catch (IOException e) { return null; }
	}
	public static Bitmap decodeStream(InputStream in) { return decodeStream(in, null, null); }
	public static Bitmap decodeStream(InputStream in, Rect pad, Options o) {
		if (in == null) return null;
		try { byte[] b = in.readAllBytes(); return decodeByteArray(b, 0, b.length, o); } catch (IOException e) { return null; }
	}
	public static Bitmap decodeResource(android.content.res.Resources r, int id) { return decodeResource(r, id, null); }
	public static Bitmap decodeResource(android.content.res.Resources r, int id, Options o) { File f = r.file(id); return f == null ? null : decodeFile(f.getPath(), o); }
	public static Bitmap decodeFileDescriptor(FileDescriptor fd) { return decodeStream(new FileInputStream(fd)); }
}
