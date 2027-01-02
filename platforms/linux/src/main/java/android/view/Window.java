// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.view;

import android.content.Context;
import android.graphics.drawable.Drawable;

/** The window of the activity: it has no surface of its own, only the place keys go when the app itself does not want them. */
public class Window {
	/** Sends a key into the page on screen; true when the page used it. */
	public interface KeySink { boolean send(KeyEvent e); }
	public KeySink keySink = e -> false;

	private final Context context;
	private final View decor;
	private final WindowManager.LayoutParams attributes = new WindowManager.LayoutParams();
	private Callback callback;

	public Window(Context c) {
		context = c;
		decor = new View(c);
		if (c instanceof Callback cb) callback = cb;
	}

	public Context getContext() { return context; }
	public View getDecorView() { return decor; }
	public View peekDecorView() { return decor; }
	public WindowManager.LayoutParams getAttributes() { return attributes; }
	public void setAttributes(WindowManager.LayoutParams p) { }
	public Callback getCallback() { return callback; }
	public void setCallback(Callback c) { callback = c; }
	public boolean superDispatchKeyEvent(KeyEvent e) { return keySink.send(e); }
	public void addFlags(int f) { }
	public void clearFlags(int f) { }
	public void setFlags(int f, int mask) { }
	public void setLayout(int w, int h) { }
	public void setDimAmount(float f) { }
	public void setBackgroundDrawable(Drawable d) { }
	public void setNavigationBarColor(int c) { }
	public void setStatusBarColor(int c) { }
	public void setNavigationBarContrastEnforced(boolean b) { }
	public void setStatusBarContrastEnforced(boolean b) { }
	public void setSoftInputMode(int m) { }
	public void setSustainedPerformanceMode(boolean b) { }
	public void setPreferMinimalPostProcessing(boolean b) { }
	public WindowInsetsController getInsetsController() { return null; }

	public int getNavigationBarColor() { return 0; }
	public int getStatusBarColor() { return 0; }
	public boolean isNavigationBarContrastEnforced() { return false; }
	public boolean isStatusBarContrastEnforced() { return false; }

	public interface OnWindowDismissedCallback { void onWindowDismissed(boolean finishTask, boolean suppressWindowTransition); }

	public interface Callback {
		boolean dispatchKeyEvent(KeyEvent e);
		boolean dispatchKeyShortcutEvent(KeyEvent e);
		boolean dispatchTouchEvent(MotionEvent e);
		boolean dispatchTrackballEvent(MotionEvent e);
		boolean dispatchGenericMotionEvent(MotionEvent e);
		boolean dispatchPopulateAccessibilityEvent(android.view.accessibility.AccessibilityEvent e);
		View onCreatePanelView(int f);
		boolean onCreatePanelMenu(int f, Menu m);
		boolean onPreparePanel(int f, View v, Menu m);
		boolean onMenuOpened(int f, Menu m);
		boolean onMenuItemSelected(int f, MenuItem i);
		void onWindowAttributesChanged(WindowManager.LayoutParams p);
		void onContentChanged();
		void onWindowFocusChanged(boolean f);
		void onAttachedToWindow();
		void onDetachedFromWindow();
		void onPanelClosed(int f, Menu m);
		boolean onSearchRequested();
		boolean onSearchRequested(SearchEvent e);
		ActionMode onWindowStartingActionMode(ActionMode.Callback c);
		ActionMode onWindowStartingActionMode(ActionMode.Callback c, int type);
		void onActionModeStarted(ActionMode m);
		void onActionModeFinished(ActionMode m);
	}
}
