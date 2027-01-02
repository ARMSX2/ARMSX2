// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content.res;

import java.io.*;

/** The app's assets, as plain files in the assets folder beside the program. */
public final class AssetManager {
	private final File root;
	public AssetManager(File root) { this.root = root; }
	public InputStream open(String name) throws IOException { return new FileInputStream(new File(root, name)); }
	public String[] list(String path) throws IOException { String[] l = new File(root, path).list(); return l == null ? new String[0] : l; }
	/** A file's path, for code that wants more than a stream. */
	public File file(String name) { return new File(root, name); }
}
