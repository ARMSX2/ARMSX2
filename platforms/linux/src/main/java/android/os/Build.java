// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.nio.file.Files;
import java.nio.file.Path;

/** The machine, as the pages and problem reports print it. The version is the one whose code paths the stand-ins cover. */
public class Build {
	private static String read(String file, String fallback) {
		try { return Files.readString(Path.of(file)).replace('\0', ' ').trim(); } catch (Exception e) { return fallback; }
	}

	public static final String UNKNOWN = "unknown";
	public static final String MODEL = read("/sys/firmware/devicetree/base/model", read("/sys/class/dmi/id/product_name", "Linux"));
	public static final String MANUFACTURER = "Linux", BRAND = "Linux", TYPE = "user", TAGS = "", USER = "", HOST = "", BOOTLOADER = UNKNOWN;
	public static final String DEVICE = MODEL, PRODUCT = MODEL, BOARD = MODEL, HARDWARE = "linux", ID = System.getProperty("os.version", ""), DISPLAY = ID;
	public static final String FINGERPRINT = "linux/" + ID, SOC_MODEL = UNKNOWN, SOC_MANUFACTURER = UNKNOWN, CPU_ABI = "arm64-v8a", CPU_ABI2 = "";
	public static final String[] SUPPORTED_ABIS = {"arm64-v8a"}, SUPPORTED_64_BIT_ABIS = SUPPORTED_ABIS, SUPPORTED_32_BIT_ABIS = {};
	public static final long TIME = 0;
	public static final boolean IS_ENG = false;

	public static class VERSION {
		public static final int SDK_INT = Integer.parseInt("33"), PREVIEW_SDK_INT = 0;
		public static final String RELEASE = ID, CODENAME = "REL", INCREMENTAL = "", SECURITY_PATCH = "";
	}

	public static class VERSION_CODES {
		public static final int LOLLIPOP = 21, M = 23, N = 24, N_MR1 = 25, O = 26, O_MR1 = 27, P = 28, Q = 29, R = 30, S = 31, S_V2 = 32,
			TIRAMISU = 33, UPSIDE_DOWN_CAKE = 34, VANILLA_ICE_CREAM = 35, BAKLAVA = 36;
	}
}
