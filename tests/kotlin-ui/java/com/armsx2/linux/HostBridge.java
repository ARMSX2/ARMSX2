// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux;

import kr.co.iefriends.pcsx2.NativeApp;

import org.jetbrains.skia.BackendRenderTarget;
import org.jetbrains.skia.Canvas;
import org.jetbrains.skia.ColorAlphaType;
import org.jetbrains.skia.ColorSpace;
import org.jetbrains.skia.ColorType;
import org.jetbrains.skia.DirectContext;
import org.jetbrains.skia.ImageInfo;
import org.jetbrains.skia.Paint;
import org.jetbrains.skia.Rect;
import org.jetbrains.skia.Surface;
import org.jetbrains.skia.SurfaceColorFormat;
import org.jetbrains.skia.SurfaceOrigin;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.PrintStream;
import java.net.StandardProtocolFamily;
import java.net.UnixDomainSocketAddress;
import java.nio.ByteBuffer;
import java.nio.channels.Channels;
import java.nio.channels.ServerSocketChannel;
import java.nio.channels.SocketChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;

/**
 * Stands in for the Kotlin UI in run.py. It draws four coloured areas and takes commands from a socket, one line
 * each, answered by one line.
 *
 * The picture: opaque red and green on top, half transparent blue at the bottom left, nothing at the bottom right.
 * A stripe in the middle of the red changes with every "redraw".
 */
public final class HostBridge {
	static { System.loadLibrary("emucore"); }

	public static native void setVisible(boolean visible, boolean opaque);
	public static native void invalidate();
	public static native void setBaseSetting(String section, String key, String type, String value);
	public static native void commitBaseSettings();
	public static native String[] getBaseSettings();
	public static native String[] getInputOptions();
	public static native String[] getInputProfiles();
	public static native boolean saveInputProfile(String name, boolean overwrite);
	public static native boolean loadInputProfile(String name);
	public static native boolean regionalCircleConfirm();
	public static native void osdMessage(String text, float seconds);
	public static native void exitApp();

	private static final List<String> events = new ArrayList<>();
	private static final CountDownLatch exit = new CountDownLatch(1);
	private static volatile int version = 1;
	private static volatile boolean throwInDraw;
	private static volatile boolean failDraw;

	/** Every upcall is noted with its thread, for run.py to check. */
	public static void note(String event) {
		synchronized (events) { events.add(Thread.currentThread().getName() + " " + event); }
	}

	// Upcalls -------------------------------------------------------------------------------------------------

	static void run(String dataRoot, String resources, String uiDir, int w, int h, float refresh, boolean library, String resumeState) throws Exception {
		System.setProperty("testsdl", Path.of(uiDir, "testsdl.so").toString());
		note("run " + w + "x" + h + " " + refresh + " library=" + library);
		Thread server = new Thread(() -> serve(Path.of(System.getenv("XDG_RUNTIME_DIR"), "ui.sock")), "commands");
		server.setDaemon(true);
		server.start();
		if (library)
			setVisible(true, true);
		exit.await();
		note("run ends");
	}

	private static DirectContext context;
	private static BackendRenderTarget target;
	private static Surface surface;
	private static long surfaceImage;
	private static int surfaceW, surfaceH, gpuVersion;

	static boolean gpuInit(long instance, long physicalDevice, long device, long queue, int family, long getInstanceProcAddr,
		long getDeviceProcAddr, int apiVersion) {
		note("gpuInit");
		failDraw = false;
		context = DirectContext.Companion.makeVulkan(instance, physicalDevice, device, queue, family, getInstanceProcAddr,
			getDeviceProcAddr, apiVersion, null);
		return true;
	}

	static int gpuDraw(long image, int format, int usage, int w, int h) {
		if (failDraw)
			return -1;
		if (throwInDraw) {
			throwInDraw = false;
			throw new IllegalStateException("asked to fail");
		}
		if (surface == null || surfaceImage != image || surfaceW != w || surfaceH != h) {
			closeSurface();
			target = BackendRenderTarget.Companion.makeVulkan(w, h, image, 0, 0, format, usage, 1, 1);
			surface = Surface.Companion.makeFromBackendRenderTarget(context, target, SurfaceOrigin.TOP_LEFT,
				SurfaceColorFormat.RGBA_8888, ColorSpace.Companion.getSRGB(), null);
			surfaceImage = image;
			surfaceW = w;
			surfaceH = h;
			gpuVersion = 0;
			note("gpuDraw new " + w + "x" + h);
		}
		if (gpuVersion == version)
			return 0;
		gpuVersion = version;
		draw(surface.getCanvas(), w, h, gpuVersion);
		context.flushAndSubmit(surface, false);
		return 1;
	}

	private static void closeSurface() {
		if (surface != null) surface.close();
		if (target != null) target.close();
		surface = null;
		target = null;
	}

	static void gpuShutdown(boolean deviceLost) {
		note("gpuShutdown lost=" + deviceLost);
		if (deviceLost) context.abandon();
		closeSurface();
		context.close();
		context = null;
		softwareVersion = 0;
	}

	private static int softwareVersion, softwareW, softwareH;

	static boolean softwareDraw(ByteBuffer rgba, int w, int h, int stride) {
		if (softwareVersion == version && softwareW == w && softwareH == h)
			return false;
		softwareVersion = version;
		softwareW = w;
		softwareH = h;
		note("softwareDraw " + w + "x" + h);
		ImageInfo info = new ImageInfo(w, h, ColorType.RGBA_8888, ColorAlphaType.PREMUL, ColorSpace.Companion.getSRGB());
		try (Surface s = Surface.Companion.makeRasterN32Premul(w, h); var bitmap = new org.jetbrains.skia.Bitmap()) {
			draw(s.getCanvas(), w, h, softwareVersion);
			bitmap.allocPixels(info);
			s.readPixels(bitmap, 0, 0);
			rgba.put(0, bitmap.readPixels(info, stride, 0, 0));
		}
		return true;
	}

	private static void draw(Canvas canvas, int w, int h, int v) {
		canvas.clear(0);
		fill(canvas, 0xFFFF0000, 0, 0, w / 2f, h / 2f);
		fill(canvas, 0xFF00FF00, w / 2f, 0, w / 2f, h / 2f);
		fill(canvas, 0x800000FF, 0, h / 2f, w / 2f, h / 2f);
		fill(canvas, 0xFF000000 | (v * 40 & 0xFF), 0, h / 4f, w / 2f, h / 16f);
	}

	private static void fill(Canvas canvas, int color, float x, float y, float w, float h) {
		try (Paint paint = new Paint()) {
			paint.setAntiAlias(false);
			paint.setColor(color);
			canvas.drawRect(Rect.Companion.makeXYWH(x, y, w, h), paint);
		}
	}

	private static volatile int presented;

	static void onPresented(long nanoTime) { presented++; }
	static int[] panel(boolean connected, float x, float y, boolean held) { return new int[0]; }
	static void onResize(int w, int h, float refresh) { note("onResize " + w + "x" + h + " " + refresh); }
	static void onKey(int device, int source, int key, int scan, boolean down, int repeat) {
		note("onKey " + device + " 0x" + Integer.toHexString(source) + " " + key + (down ? " down " : " up ") + (repeat > 0 ? "repeat" : "0"));
	}
	static void onAxes(int device, float x, float y, float z, float rz, float lt, float rt, float hx, float hy) {
		note(String.format("onAxes %d %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f", device, x, y, z, rz, lt, rt, hx, hy));
	}
	static void onPointer(int action, int id, float x, float y, boolean touch, int buttons, float scroll) {
		note(String.format("onPointer %d %d %.0f %.0f %b %d %.1f", action, id, x, y, touch, buttons, scroll));
	}
	static void onText(String text) { note("onText " + text); }
	static void onDevice(int device, String name, int vendor, int product, boolean nintendo, boolean connected) {
		note("onDevice " + device + " '" + name + "' " + vendor + ":" + product + " nintendo=" + nintendo + " " + connected);
	}
	static void openPauseMenu() {
		note("openPauseMenu");
		setVisible(true, false);
	}
	static void resumeFailed() { note("resumeFailed"); }
	static void saveStateAndExit() { note("saveStateAndExit"); }
	static void adoptGame(String path, String serial, String title, boolean externalLauncher)
	{
		note("adoptGame '" + path + "' '" + serial + "' '" + title + "' externalLauncher=" + externalLauncher);
	}
	static void requestExit() {
		note("requestExit");
		exit.countDown();
	}

	// Commands ------------------------------------------------------------------------------------------------

	private static void serve(Path path) {
		try (ServerSocketChannel server = ServerSocketChannel.open(StandardProtocolFamily.UNIX)) {
			Files.deleteIfExists(path);
			server.bind(UnixDomainSocketAddress.of(path));
			while (true) {
				try (SocketChannel client = server.accept()) {
					BufferedReader in = new BufferedReader(new InputStreamReader(Channels.newInputStream(client), StandardCharsets.UTF_8));
					PrintStream out = new PrintStream(Channels.newOutputStream(client), true, StandardCharsets.UTF_8);
					for (String line; (line = in.readLine()) != null;) {
						String answer;
						try {
							answer = command(line.split("\t", -1));
						} catch (Throwable e) {
							answer = "error " + e;
						}
						out.println(answer.replace("\n", "\\n"));
					}
				}
			}
		} catch (Exception e) {
			e.printStackTrace();
		}
	}

	private static volatile String bootResult = "none";

	private static String command(String[] c) throws Exception {
		switch (c[0]) {
			case "visible": setVisible(c[1].equals("1"), c[2].equals("1")); return "ok";
			case "redraw": version++; invalidate(); return Integer.toString(version);
			case "presented": return Integer.toString(presented);
			case "throw": throwInDraw = true; version++; invalidate(); return "ok";
			case "failDraw": failDraw = true; version++; invalidate(); return Integer.toString(version);
			case "set": setBaseSetting(c[1], c[2], c[3], c.length > 4 ? c[4].replace("\\n", "\n") : null); return "ok";
			case "commit": commitBaseSettings(); return "ok";
			case "circle": return Boolean.toString(regionalCircleConfirm());
			case "settings": return String.join("\u001f", getBaseSettings());
			case "inputOptions": return String.join("\u001f", getInputOptions());
			case "profiles": return String.join("\u001f", getInputProfiles());
			case "saveProfile": return Boolean.toString(saveInputProfile(c[1], Boolean.parseBoolean(c[2])));
			case "loadProfile": return Boolean.toString(loadInputProfile(c[1]));
			case "osd": osdMessage(c[1], Float.parseFloat(c[2])); return "ok";
			case "events":
				synchronized (events) {
					String all = String.join("\u001f", events);
					events.clear();
					return all;
				}
			case "boot": {
				bootResult = "running";
				Thread t = new Thread(() -> {
					boolean booted = NativeApp.runVMThread(c[1]);
					bootResult = booted + " " + NativeApp.getLastBootResult() + " " + NativeApp.getLastBootError();
				}, "boot");
				t.setDaemon(true);
				t.start();
				return "ok";
			}
			case "bootResult": return bootResult;
			case "active": return Boolean.toString(NativeApp.hasActiveVM());
			case "pause": NativeApp.pause(); return "ok";
			case "resume": NativeApp.resume(); return "ok";
			case "shutdown": NativeApp.shutdownVM(false); return "ok";
			case "frames": return Integer.toString(NativeApp.getPresentedFrameCount());
			case "panel": {
				int[] frame = new int[2048];
				new com.armsx2.gamepanel.GamePanelNative().read(frame);
				// Id, Generation, Valid, Scene in GamePanelFrame.
				return frame[0] + " " + frame[2] + " " + frame[1] + " " + frame[37];
			}
			case "outline": {
				var receiver = new com.armsx2.gamepanel.PictureReceiver();
				int missing = new com.armsx2.gamepanel.GamePanelNative().load(
					Integer.parseInt(c[1]), Integer.parseInt(c[2]), Integer.parseInt(c[3]), 2, receiver);
				return missing + " " + receiver.received;
			}
			case "renderer":
				switch (c[1]) {
					case "software": NativeApp.renderSoftware(); break;
					case "vulkan": NativeApp.renderVulkan(); break;
				}
				return "ok";
			case "upscale": NativeApp.renderUpscalemultiplier(Float.parseFloat(c[1])); return "ok";
			case "slot": return NativeApp.getGamePathSlot(Integer.parseInt(c[1]));
			case "save": return Boolean.toString(NativeApp.saveStateToSlot(Integer.parseInt(c[1])));
			case "load": return Boolean.toString(NativeApp.loadStateFromSlot(Integer.parseInt(c[1])));
			case "sdl": return TestSDL.command(c);
			case "exit": exitApp(); return "ok";
			default: return "error unknown command " + c[0];
		}
	}
}
