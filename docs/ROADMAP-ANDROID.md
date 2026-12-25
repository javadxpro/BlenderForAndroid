# Android port roadmap

Target device for bring-up: **Poco X3 Pro** — Snapdragon 860 (SM8150-AC),
Adreno 640, 8 GB RAM, Android 13 / MIUI 14, **rooted (Magisk)**.

Status of the pinned upstream commit: `be07d99aaed8df8a9b47d73b7726f721b94b74e3`.

---

## 1. What upstream does *not* provide

Checked against the pinned commit (GitHub mirror, file-by-file):

| Question | Finding |
|---|---|
| Any `ANativeWindow` usage in Blender? | **None.** Repo-wide code search returns 0 results. |
| Any `vkCreateAndroidSurfaceKHR` call? | **None.** The symbol only appears inside `extern/volk/volk.c` (the Vulkan loader). `GHOST_ContextVK.cc` only creates Win32 / Xlib / Wayland surfaces. |
| Android platform CMake file? | Does not exist upstream; this repo adds `platform_android.cmake`. |
| GLES shader path? | Does not exist. `source/blender/gpu/opengl/gl_shader.cc` hardcodes `"#version 430\n"` (lines 1058, 1105, 1132, 1170). |

So every layer above GHOST (windowing surface, app packaging, GPU backend
selection, input) has to be added by this port.

## 2. GPU backend: the decision that drives everything

Two candidate backends, both verified against the pinned sources.

### Route A — keep the OpenGL backend, run it on **Zink + Turnip** (Mesa)

Blender's GL backend needs desktop **OpenGL 4.3** and compiles desktop GLSL 4.30.
Android has no desktop GL, but Mesa on Adreno can provide it:

- **Turnip** = Mesa's open-source Vulkan driver for Adreno (`a6xx`), supports
  Vulkan 1.3/1.4 on Adreno 640.
- **Zink** = Mesa's OpenGL-on-Vulkan driver; exposes GL 4.6 on top of Turnip.

No GPU-module code changes: `GHOST_ContextEGL` already does everything through
libepoxy/EGL, so shipping Mesa's `libEGL`/`libGLESv2` (Android EGL platform) and
pointing the loader at them is enough. Requires the driver to be reachable
(easy: the device is rooted — install as a Magisk module / `/vendor/etc/...`,
or bundle app-local and set env vars).

### Route B — native Vulkan backend

Blender's Vulkan backend requirements, read from `gpu/vulkan/vk_backend.cc`:

- `VkApplicationInfo::apiVersion = VK_API_VERSION_1_2` (line 258)
- required device features: `timelineSemaphore` (1.2), `bufferDeviceAddress` (1.2),
  `shaderDrawParameters` (1.1), plus earlier core features (lines 183–193)
- required device extensions: `VK_KHR_swapchain`, `VK_KHR_dynamic_rendering` (lines 203–210)

**The stock Qualcomm driver on Adreno 640 exposes Vulkan 1.1.x**, so it fails the
`timelineSemaphore` / `bufferDeviceAddress` checks and Blender refuses to start.
Route B therefore also depends on **Turnip** — with the Vulkan path the port must
additionally implement Android surface creation (`vkCreateAndroidSurfaceKHR` over
the `ANativeWindow` that SDL hands us) and harden the backend against Turnip quirks.

### Recommendation

Do **Route A first**: it needs an APK shell plus a Mesa/Turnip package, but *zero*
changes to Blender's GPU module. Route B is the long-term "proper" path (no
translation layer in between) and is worth doing once the app boots — the two
share all the packaging and input work, so A does not block B.

Do **not** plan on porting the shaders to GLES 3.2: it is a repo-wide GLSL rewrite
plus capability rework, strictly more work than either route above.

## 2b. Measured device report (Poco X3 Pro, MIUI 14, Android 13, rooted)

First on-device run of the M1 probe (release asset `m1-probe`):

```
SDL 3.4.22 | SDL video driver: android
ANativeWindow = 0xb400007a98603010          # property path works
EGL 1.5 | EGL_VENDOR = Android | EGL_VERSION = 1.5 Android META-EGL
GL_VENDOR    = Qualcomm
GL_RENDERER  = Adreno (TM) 640
GL_VERSION   = OpenGL ES 3.2 V@0502.0 (GIT@83a0eede45, 2021-11-18)
GLSL_VERSION = OpenGL ES GLSL ES 3.20
surface 1080x2189 — 60.4 fps sustained
eglSwapBuffers failed: 0x300d (EGL_BAD_SURFACE) when the app is backgrounded
```

Conclusions:

- **Windowing is solved.** The SDL-window + `ANativeWindow` + `EGL_DEFAULT_DISPLAY`
  + GLES path that `GHOST_ContextSDL_EGL` relies on works at display refresh rate.
- **The stock driver cannot run either Blender backend.** GLES 3.2 has no desktop
  GL 4.3 / GLSL 4.30 (the GL backend's shaders are `#version 430`), and this
  driver is Vulkan 1.1-era, so it fails the Vulkan 1.2 `timelineSemaphore` /
  `bufferDeviceAddress` gate.
- **Turnip (Mesa's open-source Adreno Vulkan driver) is therefore mandatory** for
  this device, which is only possible because it is rooted. It enables either:
  - Vulkan backend (Vulkan 1.3+), or
  - GL backend through Zink (GL 4.6 on top of Turnip), which needs no Blender GPU
    code changes at all.
- **Surface loss must be handled** (`EGL_BAD_SURFACE` on background/foreground
  transitions); the probe now recreates the surface and logs the lifecycle events.

The probe also reports, for every Vulkan device, the exact feature set Blender
checks (`timelineSemaphore`, `bufferDeviceAddress`, `shaderDrawParameters`,
`VK_KHR_swapchain`, `VK_KHR_dynamic_rendering`) and a one-line verdict — re-run it
after installing Turnip to confirm the gate flips to `YES`.

### Measured, probe v2 (the gate, in numbers)

Everything above was confirmed by measurement instead of inference — this is the
verbatim verdict block from `blender-android-m1-probe.apk` (tag `m1-probe`) after
the v2 instrumentation:

```
probe starting (SDL 3.4.22)
Vulkan loader: 1.3.0
Vulkan physical devices: 1
[0] Adreno (TM) 640 | device api 1.1.128 | driver 0x801f6000 | type 1
[0] features: timelineSemaphore=0 bufferDeviceAddress=0 shaderDrawParameters=1
[0] extensions: swapchain=1 dynamic_rendering=0 (feature=0)
[0] Blender Vulkan backend usable here: NO
SDL video driver: android
ANativeWindow = 0xb400007a985c5010
EGL 1.5 | GL_VENDOR = Qualcomm | GL_RENDERER = Adreno (TM) 640
GL_VERSION = OpenGL ES 3.2 V@0502.0 | GLSL_VERSION = OpenGL ES GLSL ES 3.20
Blender GL backend (needs desktop GL 4.3 / GLSL 4.30): NOT available
pixel size changed: 1080x2189
eglSwapBuffers failed: 0x300d — recreating the surface      (<- handled)
```

So the *loader* is new (1.3.0) but the *ICD* is the 2021 Qualcomm one at API
1.1.128. Both routes are blocked on the same single item: a modern Vulkan ICD on
this GPU. Not a Blender problem, not a build problem.

## 2c. Turnip: the one dependency everything else waits on

`tools/turnip/build_turnip.sh` + `.github/workflows/turnip.yml` cross-build Mesa's
freedreno Vulkan driver for Android/arm64 (kgsl backend) with the NDK, and publish
`turnip-magisk.zip` (release tag `turnip`).

How Android accepts a driver at all — this is why the obvious approach is wrong:

- The Android Vulkan loader has **no** `VK_ICD_FILENAMES` / `VK_DRIVER_FILES`
  support for apps; it always calls `hw_get_module("vulkan")`, i.e. it dlopens
  `/vendor/lib64/hw/vulkan.<ro.hardware.vulkan>.so`. Those are system paths, so
  normally nothing user-installable can change them
  ([Khronos loader docs](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderDriverInterface.md)).
- A Magisk module *can*, because Magisk overlays `/vendor`: ship
  `system/vendor/lib64/hw/vulkan.turnip.so` and `resetprop ro.hardware.vulkan turnip`.
  Root is therefore not a convenience here, it is the mechanism.
- The alternative (no root, per-process) is `libadrenotools`-style hooking, which
  only works for apps that own their Vulkan entry point. Blender links the NDK
  Vulkan stub against the *system* loader, so it cannot pick a private ICD without
  a linker-namespace hook. Keep it as a later nicety, not the plan.
- Consequence for Route B: `GHOST_ContextVK.cc` upstream only implements Win32,
  Xlib, Wayland and Metal surfaces (`GHOST_ContextVK.cc` @ `be07d99`, no
  `VK_KHR_android_surface` anywhere), so the Vulkan backend needs a new Android
  surface path. Route A needs zero Blender GPU changes. **Route A stays primary**;
  B becomes a GHOST patch we can attempt once A boots.

Order of work: Turnip → probe verdict must flip to `YES` on device → only then the
GL/Zink build of Mesa (gallium `zink` + `libEGL`/`libGLESv2`) matters.

### Turnip: built and published

CI run `51775052681` (`.github/workflows/turnip.yml`) green, Mesa **26.3.3**,
kgsl backend, NDK r27c clang, API 33. Assets on release tag `turnip`:

| asset | size | what it is |
| --- | --- | --- |
| `turnip-magisk.zip` | 2,843,363 B | Magisk module: `/vendor/lib64/hw/vulkan.turnip.so` + `ro.hardware.vulkan=turnip` |
| `turnip-aarch64.tar.gz` | 2,841,454 B | raw `vulkan.turnip.so` + AdrenoTools-style `meta.json` |
| `build-info.txt` | 3,119 B | resolved Mesa version, ELF header, `DT_NEEDED` |
| `turnip-magisk.zip.sha256` | 84 B | checksum |

Install on the phone (no adb): Magisk app → Modules → Install from storage →
`turnip-magisk.zip` → reboot. The module ships `action.sh` to flip
`ro.hardware.vulkan` back to `adreno` (reboot required) without uninstalling.
Verification: re-run the probe APK; `timelineSemaphore`/`bufferDeviceAddress`/
`dynamic_rendering` should read 1 and the verdict should say `YES`, with
`[0] Adreno (TM) 640 | device api 1.3.x` instead of `1.1.128`.

Four failures worth remembering, each one cost a CI run:

- GitLab's `/-/archive/` endpoint serves an HTML bot-check page to CI clients →
  `unzip: End-of-central-directory signature not found`. Use
  `https://archive.mesa3d.org/mesa-<ver>.tar.xz`.
- `meson.build` needs `glslangValidator` at configure time even for a
  Vulkan-only build → `glslang-tools`.
- Mesa 26.3 resolves `libarchive`/`libxml2` for the freedreno tools regardless of
  `-Dtools=`, and the vendored `subprojects/libarchive` then wants bionic-side
  openssl. `--wrap-mode=nofallback` makes the (optional) lookup simply miss;
  Mesa main fixes this properly in `b919d7741c`.
- A bare `pkg-config = '/usr/bin/pkg-config'` in the cross file leaks *host*
  libraries into the cross build (that is how the runner's `zstd.h` got in).
  Scope `PKG_CONFIG_LIBDIR` to an empty dir; the NDK ships no `.pc` files.

### 2d. Turnip without root: app-scoped driver (implemented in the probe)

Swapping the system ICD works, but it applies to *every* Vulkan app on the phone
(games included). The same result inside one process needs no root at all:

1. **Ship the driver in the APK.** `libvulkan_turnip.so` goes into
   `android/app/src/main/jniLibs/arm64-v8a/` (downloaded from the `turnip`
   release in CI, not committed). PackageManager installs it into
   `nativeLibraryDir`, and `android:extractNativeLibs="true"` +
   `useLegacyPackaging` guarantee a real file exists there — Android 10+ forbids
   `dlopen()` of executables from the writable data directory, so "extract the
   .so to `filesDir` at runtime" is not an option.
2. **Find that directory without JNI:** `dladdr()` on a function in our own
   `libmain.so` returns its own path, and the directory of that path *is*
   `nativeLibraryDir`. No package name, no JNI, reusable by the Blender app.
3. **ICD manifest at runtime.** A JSON manifest (a *data* file, so the data dir is
   allowed) is written with an absolute `library_path` to the bundled driver.
4. **Tell the loader before the first Vulkan call:** `VK_DRIVER_FILES` and
   `VK_ICD_FILENAMES` are set, then `vkCreateInstance` runs.

The probe logs the whole chain and ends with a verdict that separates the two
possible failures:

```
turnip: bundled driver: /data/app/.../lib/arm64/libvulkan_turnip.so
turnip: dlopen OK | vk_icdNegotiateLoaderICDInterfaceVersion present
turnip: ICD manifest written: /data/user/0/org.blender.android/files/turnip/turnip_icd.json
turnip: VK_DRIVER_FILES/VK_ICD_FILENAMES -> .../turnip_icd.json
[0] driver: name="..." id=... (Mesa Turnip=...)
Turnip active in this process: YES|NO
```

- `YES` → the app-scoped path works end to end; the Magisk module becomes an
  optional fallback and the Blender app just reuses this helper.
- `NO` **with** the `turnip:` lines → the Android 13 loader ignored both
  variables (the documented behaviour of the AOSP loader, which only walks
  `hw_get_module("vulkan")`). The fix is then a *private* Vulkan loader built from
  `KhronosGroup/Vulkan-Loader` and shipped as the APK's own `libvulkan.so`, which
  does honour the variables and only affects our process.
- `NO` **without** them → the driver was not bundled (CI warning) or failed to
  `dlopen`; the log line says which.

Important when testing: disable the `turnip` Magisk module first and reboot,
otherwise the system ICD *is* Turnip and `YES` proves nothing.

### What the first app-scoped attempt measured

The probe found and opened the driver, then `dlopen` failed:

```
turnip: bundled driver: /data/app/~~…/lib/arm64/libvulkan_turnip.so
turnip: dlopen failed: library "libhardware.so" not found:
        needed by …/libvulkan_turnip.so in namespace clns-4
```

That is the packaging constraint of this route, and it is *not* visible when the
driver is installed system-wide:

- Building with `platforms=android` + `android-stub=true` leaves `DT_NEEDED`
  entries on AOSP-private libraries. The final list is
  `libhardware.so, liblog.so, libnativewindow.so, libsync.so, libm.so, libz.so,
  libdl.so, libc.so`. Inside the `sphal`/vendor namespace (Magisk route) those
  resolve on the device; an **app** namespace only exposes NDK public libraries,
  so `libhardware.so` and `libsync.so` must ship with the driver. Mesa's own stub
  builds of both are bundled into `deps/` and copied into `jniLibs` next to the
  driver, where the namespace search finds them by soname (Android ignores
  `DT_RPATH`, so "just add an rpath" is not an option).
- `libc++_shared.so` was in that list too. It is not part of Android and this app
  links `c++_static`, so the very next `dlopen` would have failed on it. The
  driver is now linked with `-static-libstdc++` (the NDK's static-runtime switch)
  and the dependency is gone from `DT_NEEDED`.
- The build's own facts are published as the `turnip` release notes
  (`DT_NEEDED`, bundled stubs, Mesa version), so this analysis is readable through
  the API instead of being trapped in a job log.

## 3. Milestones

### M0 — trustworthy build pipeline (done in this branch)
- Patch is verified to apply cleanly to the pinned commit, and CI runs
  `git apply --check` before applying, so `BLENDER_COMMIT` drift fails in seconds.
- `BLENDER_HOST_TOOLS_DIR` is now mandatory on Android (fails early instead of
  dying later inside a custom command).
- Build-time `PYTHON_EXECUTABLE` is discovered (previously missing entirely for
  Android; the previous `chmod +x` workaround is gone).
- vcpkg binary cache + ccache + 6h timeout, so the job can actually finish.

### M1 — APK shell that proves the pipeline (✅ builds green in CI)
Goal: an installable debug APK that opens a window and clears it to a colour via
GLES + EGL, *before* any Blender code is involved. Everything the Blender app will
need is exercised here: ABI, SDL3 + `SDLActivity`, EGL surface lifecycle, Gradle,
artifact upload.

The scaffold now lives in `android/` (Gradle 8.12 / AGP 8.9.1 / `compileSdk 35`,
`minSdk 26`, `arm64-v8a`), with the Java glue, Gradle wrapper and icons copied
verbatim from SDL3 `release-3.4.22`, a pinned SDL3 Android build in CI, and a
`libmain.so` probe that exercises exactly the EGL/`ANativeWindow` path
`GHOST_ContextSDL_EGL` uses. See `android/README.md`. CI run `51751684918` builds it
green (`blender-android-m1-apk`, ~1.1 MB); it has not been run on hardware yet.
Fixes found by that first CI attempt: AGP required `ndkVersion` to match
`ANDROID_NDK_HOME` (CXX1100), and SDL 3.4 renamed `SDL_PATCHLEVEL` to
`SDL_MICRO_VERSION` (the probe now logs `SDL_GetVersion()`).

Remaining tasks:
- `android/` Gradle project: `settings.gradle.kts`, `app/build.gradle.kts`,
  `AndroidManifest.xml`, `res/values/strings.xml`, `MainActivity`
  (`org.libsdl.app.SDLActivity` subclass), `minSdk 26`, `targetSdk 33`,
  `abiFilters += "arm64-v8a"`, `extractNativeLibs` / `useLegacyPackaging` as needed.
- Vendor SDL's `SDLActivity.java` (from the `libsdl-org/SDL` release matching the
  vcpkg port) + `libmain.so` glue.
- `android/app/src/main/cpp/CMakeLists.txt`: tiny `libmain.so` that includes
  `<SDL3/SDL_main.h>` and draws a triangle / clears the screen.
- CI: `actions/setup-java` + Android SDK, `./gradlew assembleDebug`, upload APK.

### M2 — Blender boots inside the APK (no GPU yet) — next
- Build Blender as a **shared library** (the `blender` executable target must become
  a `.so` with an entry point callable from JNI, or be launched as a separate
  process from the app; decision recorded when M1 is green).
- `SDL_main` entry: `source/creator/creator.cc` currently has a plain
  `int main(...)`; the Android build needs `<SDL3/SDL_main.h>` and a JNI bridge.
- Smoke test without any GPU: `adb shell` run with `--version` / `-b` (background
  mode) and check the log for `makesdna`/datafile load errors.

### M3 — Route A: Mesa (Turnip + Zink) and a real viewport
- Cross-compile Mesa for Android (`gallium` drivers `freedreno` + `zink`,
  `libEGL`/`libGLESv2` for the Android EGL platform) or package prebuilt Turnip.
- Ship/patch in the driver, set `MESA_LOADER_DRIVER_OVERRIDE=zink`,
  `GALLIUM_DRIVER=zink`, Vulkan ICD selection; verify GL version string ≥ 4.3.
- First real Blender window: splash screen, default cube, outliner.

### M4 — make it usable on a phone
- Touch → mouse emulation (tap/drag/pinch), soft keyboard, UI scale
  (`--ui-scale`), tablet-friendly workspaces.
- Surface loss / pause-resume: `ANativeWindow` is invalidated on background;
  recreate the EGL surface and re-init GHOST without tearing down Blender.
- Thermal/battery: MIUI 14 kills long sessions — document "no restrictions"
  battery setting and RAM lock.

### M5 — performance & packaging
- Turnip tuning, resolution scaling, disable overlays by default, Cycles CPU
  preset for 8 cores, release APK with signing, artifact size trimming.

## 4. Device notes (Poco X3 Pro)

- `arm64-v8a` only; `minSdk 26` is fine (device is API 33).
- Root helps a lot: system-wide Turnip (Magisk module or `/vendor/etc/vulkan/icd.d`),
  and `setprop wrap.<package>` (Android 11+ supports `wrap.` for debuggable apps)
  to inject Mesa env vars into the app process.
- Adreno 640 + 8 GB: EEVEE-class GPU work will be slow even with Zink; the
  realistic workflows are modelling/prep on device and Cycles CPU renders.
