// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel;

import android.graphics.Paint;
import com.armsx2.i18n.I18n;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import org.graalvm.nativeimage.IsolateThread;
import org.graalvm.nativeimage.ObjectHandle;
import org.graalvm.nativeimage.ObjectHandles;
import org.graalvm.nativeimage.UnmanagedMemory;
import org.graalvm.nativeimage.c.function.CEntryPoint;
import org.graalvm.nativeimage.c.function.CFunctionPointer;
import org.graalvm.nativeimage.c.function.InvokeCFunctionPointer;
import org.graalvm.nativeimage.c.type.CCharPointer;
import org.graalvm.nativeimage.c.type.CIntPointer;
import org.graalvm.nativeimage.c.type.CTypeConversion;
import org.graalvm.nativeimage.c.type.VoidPointer;
import org.graalvm.word.WordFactory;

public final class NativeEntry {
    public interface MeasureTextCallback extends CFunctionPointer {
        @InvokeCFunctionPointer
        float invoke(VoidPointer user, CCharPointer utf8, int len, float size, CCharPointer family, int style);
    }

    private static final class NativeTextMeasurer implements Paint.TextMeasurer {
        private final long fnAddr;
        private final long userAddr;

        NativeTextMeasurer(long fnAddr, long userAddr) {
            this.fnAddr = fnAddr;
            this.userAddr = userAddr;
        }

        @Override
        public float measure(String text, float size, String family, int style) {
            MeasureTextCallback fn = WordFactory.pointer(fnAddr);
            VoidPointer user = WordFactory.pointer(userAddr);
            byte[] utf8 = text.getBytes(StandardCharsets.UTF_8);
            try (CTypeConversion.CCharPointerHolder cText = CTypeConversion.toCString(text);
                 CTypeConversion.CCharPointerHolder cFam = CTypeConversion.toCString(family)) {
                return fn.invoke(user, cText.get(), utf8.length, size, cFam.get(), style);
            }
        }
    }

    private static final class NativeSessionHolder {
        final DesktopSession session = new DesktopSession();
        long renderBufferAddr = 0;
        int renderBufferCap = 0;

        CCharPointer copyRender(byte[] bytes) {
            int size = bytes.length;
            if (size <= 0) {
                return WordFactory.nullPointer();
            }
            if (size > renderBufferCap) {
                if (renderBufferAddr != 0) {
                    UnmanagedMemory.free(WordFactory.pointer(renderBufferAddr));
                    renderBufferAddr = 0;
                    renderBufferCap = 0;
                }
                int newCap = Math.max(size, Math.max(renderBufferCap * 2, 16384));
                CCharPointer ptr = UnmanagedMemory.malloc(WordFactory.unsigned(newCap));
                if (ptr.isNull()) {
                    return WordFactory.nullPointer();
                }
                renderBufferAddr = ptr.rawValue();
                renderBufferCap = newCap;
            }
            CCharPointer ptr = WordFactory.pointer(renderBufferAddr);
            ByteBuffer dst = CTypeConversion.asByteBuffer(ptr, size);
            dst.put(bytes, 0, size);
            return ptr;
        }

        void close() {
            if (renderBufferAddr != 0) {
                UnmanagedMemory.free(WordFactory.pointer(renderBufferAddr));
                renderBufferAddr = 0;
                renderBufferCap = 0;
            }
        }
    }

    @CEntryPoint(name = "armsx2_gp_abi_version")
    public static int abiVersion(IsolateThread thread) {
        return 2;
    }

    @CEntryPoint(name = "armsx2_gp_schema_info")
    public static int schemaInfo(IsolateThread thread, CIntPointer outCounts) {
        try {
            if (outCounts.isNull()) {
                return 0;
            }
            int[] counts = DesktopSession.schemaCounts();
            for (int i = 0; i < counts.length; i++) {
                outCounts.write(i, counts[i]);
            }
            return counts.length;
        } catch (Throwable ignored) {
            return 0;
        }
    }

    @CEntryPoint(name = "armsx2_gp_default_miles")
    public static int defaultMiles(IsolateThread thread, CCharPointer country) {
        try {
            if (country.isNull()) {
                return 0;
            }
            return DesktopSession.defaultUsesMiles(CTypeConversion.toJavaString(country)) ? 1 : 0;
        } catch (Throwable ignored) {
            return 0;
        }
    }

    @CEntryPoint(name = "armsx2_gp_create")
    public static ObjectHandle create(IsolateThread thread, MeasureTextCallback measureFn, VoidPointer measureUser) {
        try {
            if (measureFn.isNonNull()) {
                Paint.textMeasurer = new NativeTextMeasurer(measureFn.rawValue(), measureUser.rawValue());
            } else {
                Paint.textMeasurer = Paint.Companion.getFALLBACK_MEASURER();
            }
            return ObjectHandles.getGlobal().create(new NativeSessionHolder());
        } catch (Throwable ignored) {
            return WordFactory.nullPointer();
        }
    }

    @CEntryPoint(name = "armsx2_gp_destroy")
    public static void destroy(IsolateThread thread, ObjectHandle handle) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            holder.close();
            ObjectHandles.getGlobal().destroy(handle);
        } catch (Throwable ignored) {
        }
    }

    @CEntryPoint(name = "armsx2_gp_set_i18n")
    public static void setI18n(IsolateThread thread, ObjectHandle handle, CCharPointer key, CCharPointer value) {
        try {
            if (key.isNull() || value.isNull()) {
                return;
            }
            I18n.INSTANCE.set(CTypeConversion.toJavaString(key), CTypeConversion.toJavaString(value));
        } catch (Throwable ignored) {
        }
    }

    @CEntryPoint(name = "armsx2_gp_set_miles")
    public static void setMiles(IsolateThread thread, ObjectHandle handle, int miles) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            holder.session.applyMiles(miles != 0);
        } catch (Throwable ignored) {
        }
    }

    @CEntryPoint(name = "armsx2_gp_get_miles")
    public static int getMiles(IsolateThread thread, ObjectHandle handle) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return 0;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            return holder.session.getMiles() ? 1 : 0;
        } catch (Throwable ignored) {
            return 0;
        }
    }

    @CEntryPoint(name = "armsx2_gp_update")
    public static int update(
            IsolateThread thread,
            ObjectHandle handle,
            CIntPointer frameValues,
            int frameLen,
            long nowMs,
            int vmActive,
            int paused,
            int onScreen,
            CIntPointer outDrawnItems,
            CIntPointer outBarColors,
            CIntPointer outLoadReq,
            CIntPointer outRevision) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return 0;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            int[] arr = new int[Math.max(0, frameLen)];
            if (frameValues.isNonNull()) {
                for (int i = 0; i < arr.length; i++) {
                    arr[i] = frameValues.read(i);
                }
            }
            DesktopSession.UpdateResult res = holder.session.update(arr, nowMs, vmActive != 0, paused != 0, onScreen != 0);
            if (outDrawnItems.isNonNull()) {
                outDrawnItems.write(0, res.getDrawnItems());
            }
            if (outBarColors.isNonNull()) {
                outBarColors.write(0, res.getBarGround());
                outBarColors.write(1, res.getBarText());
                outBarColors.write(2, res.getBarAccent());
            }
            if (outLoadReq.isNonNull()) {
                outLoadReq.write(0, res.getLoadGame());
                outLoadReq.write(1, res.getLoadGeneration());
                outLoadReq.write(2, res.getLoadScene());
                outLoadReq.write(3, res.getLoadMissing());
                outLoadReq.write(4, res.getLoadChanged());
            }
            if (outRevision.isNonNull()) {
                outRevision.write(0, res.getRevision());
            }
            return res.getFlags();
        } catch (Throwable ignored) {
            return 0;
        }
    }

    @CEntryPoint(name = "armsx2_gp_begin_load")
    public static ObjectHandle beginLoad(
            IsolateThread thread, ObjectHandle handle, int gameId, int generation, int scene, int missingParts) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return WordFactory.nullPointer();
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            PendingLoad load = holder.session.beginLoad(gameId, generation, scene, missingParts);
            if (load == null) {
                return WordFactory.nullPointer();
            }
            return ObjectHandles.getGlobal().create(load);
        } catch (Throwable ignored) {
            return WordFactory.nullPointer();
        }
    }

    @CEntryPoint(name = "armsx2_gp_cancel_load")
    public static void cancelLoad(
            IsolateThread thread, ObjectHandle handle, ObjectHandle loadHandle, int askedMissing, long nowMs) {
        try {
            if (loadHandle.equal(WordFactory.nullPointer())) {
                return;
            }
            PendingLoad load = ObjectHandles.getGlobal().get(loadHandle);
            ObjectHandles.getGlobal().destroy(loadHandle);
            if (handle.equal(WordFactory.nullPointer())) {
                return;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            holder.session.cancelLoad(load, askedMissing, nowMs);
        } catch (Throwable ignored) {
        }
    }

    @CEntryPoint(name = "armsx2_gp_accept_texture")
    public static void acceptTexture(
            IsolateThread thread,
            ObjectHandle handle,
            ObjectHandle loadHandle,
            CCharPointer name,
            int width,
            int height,
            int tile,
            CIntPointer pixels,
            int pixelCount) {
        try {
            if (handle.equal(WordFactory.nullPointer()) || loadHandle.equal(WordFactory.nullPointer()) || name.isNull()) {
                return;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            PendingLoad load = ObjectHandles.getGlobal().get(loadHandle);
            int[] arr = new int[Math.max(0, pixelCount)];
            if (pixels.isNonNull()) {
                for (int i = 0; i < arr.length; i++) {
                    arr[i] = pixels.read(i);
                }
            }
            holder.session.acceptTexture(load, CTypeConversion.toJavaString(name), width, height, tile, arr);
        } catch (Throwable ignored) {
        }
    }

    @CEntryPoint(name = "armsx2_gp_finish_load")
    public static void finishLoad(
            IsolateThread thread,
            ObjectHandle handle,
            ObjectHandle loadHandle,
            int askedMissing,
            int askedChanged,
            int leftParts,
            long nowMs) {
        PendingLoad load = null;
        try {
            if (loadHandle.equal(WordFactory.nullPointer())) {
                return;
            }
            load = ObjectHandles.getGlobal().get(loadHandle);
            ObjectHandles.getGlobal().destroy(loadHandle);
            if (handle.equal(WordFactory.nullPointer())) {
                return;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            holder.session.finishLoad(load, askedMissing, askedChanged, leftParts, nowMs);
        } catch (Throwable ignored) {
            try {
                if (load != null && !handle.equal(WordFactory.nullPointer())) {
                    NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
                    holder.session.cancelLoad(load, askedMissing, nowMs);
                }
            } catch (Throwable ignored2) {
            }
        }
    }

    @CEntryPoint(name = "armsx2_gp_render")
    public static CCharPointer render(
            IsolateThread thread, ObjectHandle handle, int viewWidth, int viewHeight, int barHeight, CIntPointer outLen) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                if (outLen.isNonNull()) {
                    outLen.write(0, 0);
                }
                return WordFactory.nullPointer();
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            byte[] bytes = holder.session.renderBytes(viewWidth, viewHeight, barHeight);
            CCharPointer ptr = holder.copyRender(bytes);
            if (outLen.isNonNull()) {
                outLen.write(0, ptr.isNonNull() ? bytes.length : 0);
            }
            return ptr;
        } catch (Throwable ignored) {
            if (outLen.isNonNull()) {
                outLen.write(0, 0);
            }
            return WordFactory.nullPointer();
        }
    }

    @CEntryPoint(name = "armsx2_gp_tap")
    public static int tap(IsolateThread thread, ObjectHandle handle, float viewX, float viewY, int held) {
        try {
            if (handle.equal(WordFactory.nullPointer())) {
                return 0;
            }
            NativeSessionHolder holder = ObjectHandles.getGlobal().get(handle);
            return holder.session.tap(viewX, viewY, held != 0) ? 1 : 0;
        } catch (Throwable ignored) {
            return 0;
        }
    }
}
