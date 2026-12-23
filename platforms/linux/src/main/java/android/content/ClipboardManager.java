// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content;

/** What was copied inside the app. There is no system clipboard to share it with. */
public class ClipboardManager {
	private ClipData clip;
	public void setPrimaryClip(ClipData c) { clip = c; }
	public ClipData getPrimaryClip() { return clip; }
	public boolean hasPrimaryClip() { return clip != null; }
}
