#!/usr/bin/env bash
#
# package-sdl.sh — assemble a self-contained armsx2-sdl handheld tarball.
#
# armsx2: the SDL3 frontend is a bare-kmsdrm handheld build (VK_KHR_display
# direct-display; Rocknix / Batocera run Wayland and use the Qt build instead).
# AppImages want FUSE and a desktop stack; a plain folder tarball (no FUSE /
# AppImage runtime) is the right shape for a kmsdrm device. Portable layout:
#
#   <name>/
#     armsx2-sdl            (the frontend, rpath $ORIGIN/lib)
#     pcsx2-gsrunner       (GS-dump replayer, optional, rpath $ORIGIN/lib)
#     ui/                  (Compose Native Image, Skiko, fonts and app assets)
#     resources/           (shaders + GameDB, loaded at runtime from AppRoot)
#     lib/                 (ONLY the libs we built ourselves — SDL3, shaderc,
#                           freetype, harfbuzz, plutosvg, webp, zstd, …)
#
# We deliberately bundle only the self-built libraries (those resolved from the
# deps prefix). glibc / libstdc++ / mesa / libdrm / libgbm / the Vulkan loader
# come from the device's own base system, exactly like a hand-assembled
# on-device lib/ bundle.
#
# Built against a static dependency set (ARMSX2_DEPS_STATIC=1, which is what CI
# asks for), there are no self-built shared libraries at all and lib/ does not
# appear in the tarball. The gathering below stays because a shared-mode build
# still needs it, and because it is what decides which case we are in: whatever
# resolves out of the deps prefix has to travel, however the set was built.

set -e

if [ "$#" -ne 4 ]; then
    echo "Syntax: $0 <pcsx2 dir> <build dir> <deps prefix> <output name>"
    exit 1
fi

PCSX2DIR=$1
BUILDDIR=$2
DEPSDIR=$(realpath "$3")
NAME=$4

STAGE="$NAME"
rm -rf "$STAGE"
mkdir -p "$STAGE/lib"

echo "Staging binaries…"
cp -v "$BUILDDIR/bin/armsx2-sdl" "$STAGE/"
if [ -x "$BUILDDIR/bin/pcsx2-gsrunner" ]; then
    cp -v "$BUILDDIR/bin/pcsx2-gsrunner" "$STAGE/"
fi

echo "Staging resources…"
# From the git-tracked source tree: the no-Qt handheld build does NOT populate
# $BUILDDIR/bin/resources, and the source copy matches the checked-out commit
# exactly (same approach rocknix-deploy uses).
cp -a "$PCSX2DIR/bin/resources" "$STAGE/"
if grep -qx 'ENABLE_MOBILE_GAMEDB_OVERLAY:BOOL=ON' "$BUILDDIR/CMakeCache.txt"; then
    cp "$PCSX2DIR/bin/resources-overlay/armsx2_overrides.yaml" "$STAGE/resources/"
fi
if [[ ! -s "$STAGE/resources/patches.zip" ]]; then
    cp "$PCSX2DIR/bin/resources-overlay/patches.zip" "$STAGE/resources/"
fi
python3 "$PCSX2DIR/platforms/linux/tools/stage_ui.py" "$BUILDDIR/bin/ui" "$STAGE/armsx2-sdl"

# Copy every shared lib that resolves out of the deps prefix (i.e. one we built).
gather_from_depsdir() {
    local target="$1"
    ldd "$target" 2>/dev/null | awk '{print $3}' | while read -r so; do
        [ -z "$so" ] && continue
        case "$so" in
            "$DEPSDIR"/*) cp -Lvn "$so" "$STAGE/lib/" ;;
        esac
    done
}

echo "Gathering self-built shared libraries…"
gather_from_depsdir "$STAGE/armsx2-sdl"
[ -f "$STAGE/pcsx2-gsrunner" ] && gather_from_depsdir "$STAGE/pcsx2-gsrunner"

# Chase transitive deps of the libs we just copied (a few passes converge).
for _pass in 1 2 3 4; do
    for so in "$STAGE"/lib/*.so*; do
        [ -e "$so" ] || continue
        gather_from_depsdir "$so"
    done
done

echo "Retargeting rpaths to \$ORIGIN…"
patchelf --set-rpath '$ORIGIN/lib' "$STAGE/armsx2-sdl"
[ -f "$STAGE/pcsx2-gsrunner" ] && patchelf --set-rpath '$ORIGIN/lib' "$STAGE/pcsx2-gsrunner"
for so in "$STAGE"/lib/*.so*; do
    [ -e "$so" ] || continue
    patchelf --set-rpath '$ORIGIN' "$so" 2>/dev/null || true
done

# rmdir succeeds only on an empty directory, so it doubles as the test: a
# static set leaves nothing to bundle, and shipping an empty lib/ next to a
# binary that needs no lib/ only invites someone to put something in it.
if rmdir "$STAGE/lib" 2>/dev/null; then
    echo "No self-built shared libraries to bundle (static dependency set)."
else
    echo "Bundled libraries:"
    ls -1 "$STAGE/lib" | sed 's/^/    /'
fi

echo "Creating $NAME.tar.zst…"
rm -f "$NAME.tar.zst"
tar --zstd -cf "$NAME.tar.zst" "$STAGE"
echo "Done: $(du -h "$NAME.tar.zst" | cut -f1) $NAME.tar.zst"
