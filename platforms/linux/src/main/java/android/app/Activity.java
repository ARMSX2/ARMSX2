// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.app;

import android.content.*;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.Looper;
import android.view.*;

/** The one screen of the program. Its lifecycle methods exist to be overridden; nothing calls them but the host. */
public class Activity extends ContextThemeWrapper implements Window.Callback {
	public static final int RESULT_OK = -1, RESULT_CANCELED = 0;
	private final Window window = new Window(this);
	private Intent intent = new Intent();
	private boolean finishing;

	/** Set by the host before the activity is made. */
	public static Application application;
	private final android.os.Handler main = new android.os.Handler(Looper.getMainLooper());

	public Activity() { super(application, 0); }

	public final Application getApplication() { return application; }
	public Window getWindow() { return window; }
	public WindowManager getWindowManager() { return null; }
	public Intent getIntent() { return intent; }
	public void setIntent(Intent i) { intent = i; }
	public <T extends View> T findViewById(int id) { return null; }
	public void setContentView(int id) { }
	public void setContentView(View v) { }
	public final void runOnUiThread(Runnable r) { if (Looper.getMainLooper().isCurrentThread()) r.run(); else main.post(r); }
	public void finish() { finishing = true; com.armsx2.linux.HostBridge.exitApp(); }
	public void finishAndRemoveTask() { finish(); }
	public void finishAffinity() { finish(); }
	public boolean isFinishing() { return finishing; }
	public boolean isDestroyed() { return false; }
	public boolean isChangingConfigurations() { return false; }
	public boolean isInMultiWindowMode() { return false; }
	public boolean isInPictureInPictureMode() { return false; }
	public boolean hasWindowFocus() { return true; }
	public int getTaskId() { return 1; }
	public void setRequestedOrientation(int o) { }
	public int getRequestedOrientation() { return -1; }
	public void setResult(int code) { }
	public void setResult(int code, Intent data) { }
	public void recreate() { }
	public void moveTaskToBack(boolean root) { }
	public void startLockTask() { }
	public void stopLockTask() { }
	public void onBackPressed() { }
	public void overridePendingTransition(int a, int b) { }
	public void requestPermissions(String[] p, int code) { }
	public boolean shouldShowRequestPermissionRationale(String p) { return false; }
	public ComponentName getCallingActivity() { return null; }
	public String getCallingPackage() { return null; }
	public void startActivityForResult(Intent i, int code) { startActivity(i); }

	protected void onCreate(Bundle b) { }
	protected void onStart() { }
	protected void onResume() { }
	protected void onPause() { }
	protected void onStop() { }
	protected void onDestroy() { }
	protected void onNewIntent(Intent i) { }
	public void onConfigurationChanged(Configuration c) { }
	protected void onActivityResult(int request, int result, Intent data) { }

	public boolean onKeyDown(int code, KeyEvent e) { return false; }
	public boolean onKeyUp(int code, KeyEvent e) { return false; }
	public boolean onGenericMotionEvent(MotionEvent e) { return false; }
	/** Hands the key to the page on screen, as the window does on Android. */
	public boolean dispatchKeyEvent(KeyEvent e) { return window.superDispatchKeyEvent(e); }
	public boolean dispatchKeyShortcutEvent(KeyEvent e) { return false; }
	public boolean dispatchTouchEvent(MotionEvent e) { return false; }
	public boolean dispatchTrackballEvent(MotionEvent e) { return false; }
	public boolean dispatchGenericMotionEvent(MotionEvent e) { return onGenericMotionEvent(e); }
	public boolean dispatchPopulateAccessibilityEvent(android.view.accessibility.AccessibilityEvent e) { return false; }
	public View onCreatePanelView(int f) { return null; }
	public boolean onCreatePanelMenu(int f, Menu m) { return false; }
	public boolean onPreparePanel(int f, View v, Menu m) { return false; }
	public boolean onMenuOpened(int f, Menu m) { return false; }
	public boolean onMenuItemSelected(int f, MenuItem i) { return false; }
	public void onPanelClosed(int f, Menu m) { }
	public void onWindowAttributesChanged(WindowManager.LayoutParams p) { }
	public void onContentChanged() { }
	public void onWindowFocusChanged(boolean f) { }
	public void onAttachedToWindow() { }
	public void onDetachedFromWindow() { }
	public boolean onSearchRequested() { return false; }
	public boolean onSearchRequested(SearchEvent e) { return false; }
	public ActionMode onWindowStartingActionMode(ActionMode.Callback c) { return null; }
	public ActionMode onWindowStartingActionMode(ActionMode.Callback c, int type) { return null; }
	public void onActionModeStarted(ActionMode m) { }
	public void onActionModeFinished(ActionMode m) { }
}
