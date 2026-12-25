#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Cross-build Mesa's freedreno Vulkan driver ("Turnip") for Android/arm64 and
# package it for the Poco X3 Pro (Adreno 640, MIUI 14 / Android 13).
#
# Why this exists: the measured M1 probe report (docs/ROADMAP-ANDROID.md §2b)
# shows the stock Qualcomm driver is Vulkan 1.1 with no timeline semaphores, no
# buffer device address and no dynamic rendering. Blender's Vulkan backend needs
# Vulkan 1.2 + all three, and the GL backend needs desktop GL 4.3 which the stock
# GLES 3.2 driver cannot provide either. Turnip is the only way to get a modern
# Vulkan driver on this GPU, and it is only usable because the device is rooted
# (the Android Vulkan loader ignores VK_ICD_FILENAMES/VK_DRIVER_FILES and always
# goes through hw_get_module("vulkan") -> /vendor/lib64/hw/vulkan.<ro.hardware.vulkan>.so).
#
# Outputs (into $OUT_DIR):
#   turnip-magisk.zip      Magisk module: installs /vendor/lib64/hw/vulkan.turnip.so
#                          and sets ro.hardware.vulkan=turnip (system-wide ICD swap).
#   turnip-magisk.zip.sha256
#   turnip-aarch64.tar.gz  raw vulkan.turnip.so + meta.json, for profiling/emulators
#   build-info.txt         resolved mesa ref, VERSION, soname, NEEDED entries
#
# Usage:
#   ANDROID_NDK_HOME=/opt/android-ndk-r27c MESA_VERSION=26.3.3 ./tools/turnip/build_turnip.sh
#
# Source: official release tarballs from https://archive.mesa3d.org . The GitLab
# archive endpoint is behind a bot check and returns an HTML page instead of a
# zip for CI clients (that is how the first attempt failed: "End-of-central-
# directory signature not found"), so it is not usable here.

set -euo pipefail

: "${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME to the NDK root}"
MESA_VERSION="${MESA_VERSION:-26.3.3}"
API_LEVEL="${API_LEVEL:-33}"
JOBS="${JOBS:-$(nproc)}"
WORK_DIR="${WORK_DIR:-$PWD/turnip_work}"
OUT_DIR="${OUT_DIR:-$PWD/dist}"

NDK_BIN="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
SRC_DIR="$WORK_DIR/mesa-src"
BUILD_DIR="$WORK_DIR/build-android-aarch64"

log() { printf '\n\033[1;34m==> %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31m!!! %s\033[0m\n' "$*" >&2; exit 1; }

[ -x "$NDK_BIN/aarch64-linux-android${API_LEVEL}-clang" ] \
  || die "NDK clang for API $API_LEVEL not found in $NDK_BIN"

rm -rf "$WORK_DIR" "$OUT_DIR"
mkdir -p "$WORK_DIR" "$OUT_DIR"

# ---------------------------------------------------------------------------
# 1. Mesa source
# ---------------------------------------------------------------------------
log "Fetching Mesa $MESA_VERSION"
curl -fL --retry 3 --retry-delay 5 -o "$WORK_DIR/mesa.tar.xz" \
  "https://archive.mesa3d.org/mesa-${MESA_VERSION}.tar.xz"
tar -xJf "$WORK_DIR/mesa.tar.xz" -C "$WORK_DIR"
[ -d "$WORK_DIR/mesa-$MESA_VERSION" ] || die "unexpected tarball layout for mesa-$MESA_VERSION"
mv "$WORK_DIR/mesa-$MESA_VERSION" "$SRC_DIR"
log "Mesa version: $(cat "$SRC_DIR/VERSION")"

# ---------------------------------------------------------------------------
# 2. Meson cross file (NDK clang, bionic).
#    Mesa's own Android CI uses the NDK clang driver, so no GCC toolchain is
#    needed. `platforms=android` + `android-stub=true` is the out-of-tree
#    configuration: it builds the small AOSP stub libraries (libhardware,
#    libsync, ...) that the Android WSI expects.
# ---------------------------------------------------------------------------
log "Writing cross file"
# An empty PKG_CONFIG_LIBDIR is deliberate: the NDK ships no .pc files, so a
# scoped pkg-config prevents the cross build from silently picking up host
# libraries from the runner (the first attempt found the host's zstd that way).
mkdir -p "$WORK_DIR/empty-pkgconfig"
cat >"$WORK_DIR/android-aarch64.txt" <<EOF
[binaries]
c = '$NDK_BIN/aarch64-linux-android${API_LEVEL}-clang'
cpp = '$NDK_BIN/aarch64-linux-android${API_LEVEL}-clang++'
ar = '$NDK_BIN/llvm-ar'
strip = '$NDK_BIN/llvm-strip'
c_ld = 'lld'
cpp_ld = 'lld'
pkg-config = ['env', 'PKG_CONFIG_LIBDIR=$WORK_DIR/empty-pkgconfig', '/usr/bin/pkg-config']

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'

[properties]
needs_exe_wrapper = true

[built-in options]
c_args = ['-O2']
cpp_args = ['-O2']
# Static libc++: otherwise the driver gets a DT_NEEDED on libc++_shared.so, which
# is not part of Android (our app links c++_static), so an app-side dlopen of the
# bundled driver would fail exactly like it did on libhardware.so.
cpp_link_args = ['-static-libstdc++']
EOF

cat >"$WORK_DIR/native.txt" <<'EOF'
[binaries]
c = 'cc'
cpp = 'c++'
ar = 'ar'
strip = 'strip'
EOF

# ---------------------------------------------------------------------------
# 3. Configure + build.
#
# --wrap-mode=nofallback: in Mesa 26.3.x src/freedreno/meson.build resolves
# libarchive/libxml2 unconditionally (for the afuc/crashdec tools) and falls back
# to subprojects/libarchive, whose build we do not need and which cannot find
# bionic-side openssl. Mesa main already guards this behind the tools option
# (upstream commit b919d7741c "freedreno/meson: only look up libarchive and
# libxml2 for freedreno tools"); with no fallback the dependency is simply
# reported missing and the optional tooling is skipped.
#
# Only Turnip: no gallium drivers, no EGL/GLX/GBM, so the build stays small and
# fast (a few minutes on a 4-core runner).
# ---------------------------------------------------------------------------
log "meson setup"
cd "$SRC_DIR"
meson setup "$BUILD_DIR" \
  --cross-file "$WORK_DIR/android-aarch64.txt" \
  --wrap-mode=nofallback \
  --native-file "$WORK_DIR/native.txt" \
  -Doptimization=2 -Ddebug=false -Db_ndebug=true -Dstrip=true \
  -Dplatforms=android -Dplatform-sdk-version="$API_LEVEL" -Dandroid-stub=true \
  -Dgallium-drivers= -Dvulkan-drivers=freedreno -Dvulkan-beta=true \
  -Dfreedreno-kmds=kgsl \
  -Dzstd=disabled \
  -Degl=disabled -Dglx=disabled -Dgbm=disabled \
  -Dtools= \
  -Dwerror=false

log "ninja build"
ninja -C "$BUILD_DIR" -j "$JOBS"

DRIVER_SO="$(find "$BUILD_DIR" -name 'libvulkan_freedreno.so' -type f | head -1)"
[ -n "$DRIVER_SO" ] || die "libvulkan_freedreno.so was not produced"
cp "$DRIVER_SO" "$WORK_DIR/vulkan.turnip.so"
# Android's hw_get_module() dlopens /vendor/lib64/hw/vulkan.<name>.so; give the
# file a matching soname so the linker namespace report stays readable.
patchelf --set-soname vulkan.turnip.so "$WORK_DIR/vulkan.turnip.so"

# ---------------------------------------------------------------------------
# Non-public dependencies.
#
# `platforms=android` + `android-stub=true` leaves the driver with DT_NEEDED
# entries on AOSP-private libraries (libhardware, libcutils, ...). Inside the
# *system* namespace those resolve on any device (which is why the Magisk module
# works), but an app may only access NDK public libraries, so a driver bundled in
# an APK fails with: library "libhardware.so" not found. Ship mesa's own stub
# build alongside the driver and the app-side dlopen resolves them from
# nativeLibraryDir (the app namespace search path).
log "Collecting non-public dependencies"
NEEDED_LIST=$(readelf -d "$WORK_DIR/vulkan.turnip.so" \
  | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p')
DEPS_DIR="$WORK_DIR/deps"
mkdir -p "$DEPS_DIR"
MISSING_DEPS=""
for lib in $NEEDED_LIST; do
  case "$lib" in
    # Public NDK / bionic libraries: always reachable from an app.
    libc.so|libm.so|libdl.so|liblog.so|libandroid.so|libnativewindow.so|libz.so|\
    libvulkan.so|libEGL.so|libGLESv2.so|libjnigraphics.so)
      continue
      ;;
  esac
  # libc++_shared.so is not in mesa's build tree; a matching copy comes from the
  # NDK's sysroot (same revision the driver was linked against).
  if [ "$lib" = "libc++_shared.so" ]; then
    ndk_libcxx="$NDK_BIN/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so"
    if [ -f "$ndk_libcxx" ]; then
      cp "$ndk_libcxx" "$DEPS_DIR/$lib"
      log "  bundled from NDK: $lib"
      continue
    fi
  fi
  found=$(find "$BUILD_DIR" -type f -name "$lib" | head -1)
  if [ -n "$found" ]; then
    cp "$found" "$DEPS_DIR/$lib"
    log "  bundled stub: $lib"
  else
    MISSING_DEPS="$MISSING_DEPS $lib"
    log "  !! no stub found for: $lib"
  fi
done
if [ -n "$MISSING_DEPS" ]; then
  log "WARNING: unresolved non-public dependencies:$MISSING_DEPS"
fi

log "Driver details"
{
  echo "mesa_version=$MESA_VERSION"
  echo "api_level=$API_LEVEL"
  echo "ndk=$ANDROID_NDK_HOME"
  echo "size=$(stat -c %s "$WORK_DIR/vulkan.turnip.so")"
  echo "--- readelf -h ---"
  readelf -h "$WORK_DIR/vulkan.turnip.so"
  echo "--- dynamic section ---"
  readelf -d "$WORK_DIR/vulkan.turnip.so"
  echo "--- bundled stubs (app-scoped loading) ---"
  ls -l "$DEPS_DIR" 2>/dev/null
} >"$OUT_DIR/build-info.txt" 2>&1
tail -n 20 "$OUT_DIR/build-info.txt"

# ---------------------------------------------------------------------------
# 4. Magisk module (system-wide ICD swap, needs root + reboot)
# ---------------------------------------------------------------------------
log "Packaging Magisk module"
MOD="$WORK_DIR/turnip_module"
mkdir -p "$MOD/system/vendor/lib64/hw" "$MOD/META-INF/com/google/android"
cp "$WORK_DIR/vulkan.turnip.so" "$MOD/system/vendor/lib64/hw/vulkan.turnip.so"

cat >"$MOD/module.prop" <<EOF
id=blender_turnip
name=Turnip (Mesa $MESA_VERSION) for Adreno 640
version=$MESA_VERSION
versionCode=1
author=BlenderForAndroid CI
description=Mesa freedreno Vulkan driver (kgsl) for the Adreno 640. Sets ro.hardware.vulkan=turnip so the Android Vulkan loader uses it instead of the stock 1.1 Qualcomm driver. Required by Blender: its Vulkan backend needs Vulkan 1.2 + timeline semaphores + buffer device address + dynamic rendering.
EOF

# ro.hardware.vulkan drives hw_get_module("vulkan") in the Android loader.
cat >"$MOD/system.prop" <<'EOF'
ro.hardware.vulkan=turnip
EOF

cat >"$MOD/customize.sh" <<'EOF'
set_perm_recursive $MODPATH/system 0 0 0755 0644
ui_print "- Turnip installed as /vendor/lib64/hw/vulkan.turnip.so"
ui_print "- Reboot, then run the Blender probe APK and check the verdict line"
EOF

cat >"$MOD/META-INF/com/google/android/update-binary" <<'EOF'
#################
# Magisk module installer shim
#################
umask 022
ui_print() { echo "$1"; }
OUTFD=$2
ZIPFILE=$3
. /data/adb/magisk/util_functions.sh
install_module
exit 0
EOF

printf '#MAGISK\n' >"$MOD/META-INF/com/google/android/updater-script"

# Toggle action: switch back to the stock driver without uninstalling.
cat >"$MOD/action.sh" <<'EOF'
#!/system/bin/sh
if getprop ro.hardware.vulkan | grep -q "turnip"; then
    resetprop ro.hardware.vulkan adreno
    echo "Stock Qualcomm (adreno) Vulkan driver selected. Reboot to apply."
else
    resetprop ro.hardware.vulkan turnip
    echo "Turnip Vulkan driver selected. Reboot to apply."
fi
sleep 5
EOF
chmod +x "$MOD/action.sh"

( cd "$MOD" && zip -qr -X "$OUT_DIR/turnip-magisk.zip" . )
( cd "$OUT_DIR" && sha256sum turnip-magisk.zip >turnip-magisk.zip.sha256 )

# ---------------------------------------------------------------------------
# 5. Raw driver tarball (adrenotools-style / manual experiments)
# ---------------------------------------------------------------------------
log "Packaging raw driver"
mkdir -p "$WORK_DIR/raw"
cp "$WORK_DIR/vulkan.turnip.so" "$WORK_DIR/raw/"
cat >"$WORK_DIR/raw/meta.json" <<EOF
{
  "schemaVersion": 1,
  "name": "Turnip (Mesa $MESA_VERSION, kgsl, a640)",
  "description": "Built by BlenderForAndroid CI on $(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "author": "BlenderForAndroid CI",
  "packageVersion": "1",
  "vendor": "Mesa",
  "driverVersion": "$MESA_VERSION",
  "minApi": $API_LEVEL,
  "libraryName": "vulkan.turnip.so"
}
EOF
mkdir -p "$WORK_DIR/raw/deps"
if [ -d "$DEPS_DIR" ]; then
  cp "$DEPS_DIR"/*.so "$WORK_DIR/raw/deps/" 2>/dev/null || true
fi
tar -C "$WORK_DIR/raw" -czf "$OUT_DIR/turnip-aarch64.tar.gz" .

# Release notes are generated here so the driver's own facts (version, DT_NEEDED,
# bundled stubs) are readable through the releases API, not locked inside a job log.
{
  echo "Mesa freedreno Vulkan driver (Turnip) cross-built for Android/arm64 (kgsl),"
  echo "plus the Magisk module for a system-wide ICD swap."
  echo
  echo "- Mesa \`$MESA_VERSION\`, API level $API_LEVEL, NDK \`$(basename "$ANDROID_NDK_HOME")\`"
  echo "- \`DT_NEEDED\`: \`$(echo $NEEDED_LIST | tr ' ' ',') \`"
  echo "- bundled stubs: \`$(ls "$DEPS_DIR" 2>/dev/null | tr '\n' ' ')\`"
  echo
  echo "**App-scoped use (no root):** the driver needs AOSP-private libraries"
  echo "(e.g. \`libhardware.so\`) that an app namespace cannot reach, so"
  echo "\`turnip-aarch64.tar.gz\` ships mesa's stub builds in \`deps/\` — put them"
  echo "next to \`libvulkan_turnip.so\` in the APK's jniLibs and \`dlopen\` resolves."
  echo
  echo "**System-wide use (root):** \`turnip-magisk.zip\`; Magisk overlays"
  echo "/vendor, installs \`vulkan.turnip.so\` and sets \`ro.hardware.vulkan=turnip\`."
} >"$OUT_DIR/release-body.md"

log "Done"
ls -l "$OUT_DIR"
