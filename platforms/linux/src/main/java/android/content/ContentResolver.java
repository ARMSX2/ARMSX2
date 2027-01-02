// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content;

import android.database.ContentObserver;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import java.io.*;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.*;

/** Opens files. Every address on Linux is a path or a file link, so nothing here asks another program. */
public class ContentResolver {
	public static final String SCHEME_FILE = "file", SCHEME_CONTENT = "content", SCHEME_ANDROID_RESOURCE = "android.resource";

	private static File file(Uri u) throws FileNotFoundException {
		if (u.getPath() == null || u.getScheme() != null && !u.getScheme().equals("file")) throw new FileNotFoundException(u.toString());
		return new File(u.getPath());
	}
	public final InputStream openInputStream(Uri u) throws FileNotFoundException { return new FileInputStream(file(u)); }
	// Only CreateDocument needs exclusive creation. Other callers can hold an already-created file.
	public static Uri newDocument(File target) {
		return Uri.fromFile(target).buildUpon().fragment("create").build();
	}
	public final OutputStream openOutputStream(Uri u) throws IOException { return openOutputStream(u, "wt"); }
	public final OutputStream openOutputStream(Uri u, String mode) throws IOException {
		if ("create".equals(u.getFragment()))
			return Files.newOutputStream(file(u).toPath(), StandardOpenOption.CREATE_NEW);
		return new FileOutputStream(file(u), mode.contains("a"));
	}
	public final ParcelFileDescriptor openFileDescriptor(Uri u, String mode) throws FileNotFoundException { return ParcelFileDescriptor.open(file(u), ParcelFileDescriptor.parseMode(mode)); }
	public final ParcelFileDescriptor openFileDescriptor(Uri u, String mode, CancellationSignal c) throws FileNotFoundException { return openFileDescriptor(u, mode); }
	public final String getType(Uri u) { try { return Files.probeContentType(file(u).toPath()); } catch (IOException e) { return null; } }

	/** Name and size are what callers ask a file for; other queries find nothing. */
	public final Cursor query(Uri u, String[] columns, String where, String[] args, String order) {
		File f;
		try { f = file(u); } catch (FileNotFoundException e) { return null; }
		if (!f.exists()) return null;
		String[] names = columns != null ? columns : new String[] {"_display_name", "_size"};
		android.database.MatrixCursor c = new android.database.MatrixCursor(names);
		c.addRow(Arrays.stream(names).map(n -> n.equals("_display_name") ? f.getName() : n.equals("_size") ? (Object) f.length() : n.equals("last_modified") ? f.lastModified() : null).toArray());
		return c;
	}

	public final Uri insert(Uri u, ContentValues v) { return null; }
	public final int delete(Uri u, String where, String[] args) { return 0; }
	public final int update(Uri u, ContentValues v, String where, String[] args) { return 0; }
	public List<UriPermission> getPersistedUriPermissions() { return List.of(); }
	public void takePersistableUriPermission(Uri u, int flags) { }
	public void releasePersistableUriPermission(Uri u, int flags) { }
	public final void registerContentObserver(Uri u, boolean tree, ContentObserver o) { }
	public final void unregisterContentObserver(ContentObserver o) { }
	public String[] getStreamTypes(Uri u, String filter) { return null; }
	// Named by the classes copied from Android, in code for passing objects between programs, which never happens here.
	public int getUserId() { return 0; }
	public final void registerContentObserver(Uri u, boolean tree, ContentObserver o, int user) { }
	public final android.content.res.AssetFileDescriptor openTypedAssetFileDescriptor(Uri u, String type, android.os.Bundle opts) throws FileNotFoundException { throw new FileNotFoundException(u.toString()); }
	public void notifyChange(Uri u, ContentObserver o) { }
}
