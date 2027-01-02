// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.io.*;
import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;

/** An open file whose number can be handed to native code, which then closes it. */
public class ParcelFileDescriptor implements Parcelable, Closeable {
	public static final int MODE_READ_ONLY = 0x10000000, MODE_WRITE_ONLY = 0x20000000, MODE_READ_WRITE = 0x30000000,
		MODE_CREATE = 0x08000000, MODE_TRUNCATE = 0x04000000, MODE_APPEND = 0x02000000;

	private final File file;
	private final int mode;
	private RandomAccessFile open;

	private ParcelFileDescriptor(File f, int m) throws FileNotFoundException {
		file = f;
		mode = m;
		boolean write = (m & MODE_WRITE_ONLY) != 0;
		if (write && !f.exists() && (m & MODE_CREATE) == 0) throw new FileNotFoundException(f.getPath());
		open = new RandomAccessFile(f, write ? "rw" : "r");
		try { if (write && (m & MODE_TRUNCATE) != 0) open.setLength(0); } catch (IOException e) { throw new FileNotFoundException(e.getMessage()); }
	}

	public static ParcelFileDescriptor open(File f, int mode) throws FileNotFoundException { return new ParcelFileDescriptor(f, mode); }
	public static int parseMode(String m) { return m.contains("w") ? MODE_READ_WRITE | MODE_CREATE | (m.contains("t") ? MODE_TRUNCATE : 0) : MODE_READ_ONLY; }

	public FileDescriptor getFileDescriptor() { try { return open.getFD(); } catch (IOException e) { return new FileDescriptor(); } }
	/** Not a number of its own: Java keeps those to itself. Only PS2 Mode, which is not offered here, asks for it. */
	public int getFd() { return -1; }
	public long getStatSize() { return file.length(); }

	/** The file's number, for native code to own. Java cannot give up one of its own numbers, so the file is opened again. */
	public int detachFd() {
		try (Arena arena = Arena.ofConfined()) {
			int flags = (mode & MODE_WRITE_ONLY) != 0 ? 2 : 0; // O_RDWR : O_RDONLY
			return (int) OPEN.invokeExact(arena.allocateFrom(file.getPath()), flags);
		} catch (Throwable t) {
			throw new RuntimeException(t);
		} finally {
			try { close(); } catch (IOException e) { }
		}
	}

	private static final MethodHandle OPEN = Linker.nativeLinker().downcallHandle(Linker.nativeLinker().defaultLookup().findOrThrow("open"),
		FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT), Linker.Option.firstVariadicArg(2));

	@Override public void close() throws IOException { if (open != null) open.close(); }
	@Override public int describeContents() { return 0; }
	@Override public void writeToParcel(Parcel p, int flags) { }

	public static class AutoCloseInputStream extends FileInputStream {
		public AutoCloseInputStream(ParcelFileDescriptor p) throws FileNotFoundException { super(p.file); }
	}
}
