# Android app scaffold (M1)

This directory is the Gradle project that will eventually host Blender. In
milestone **M1** it builds a *probe* app only:

- `libmain.so` ← `app/src/main/cpp/main.cpp`
- it creates an SDL window, takes the `ANativeWindow` from
  `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`, initialises EGL with
  `EGL_DEFAULT_DISPLAY` + `EGL_OPENGL_ES_API`, clears the screen to an animated
  colour and logs the real GL strings.

That is exactly the surface/context path `GHOST_ContextSDL_EGL` uses, so a green
probe means the windowing plumbing of the port is sound — the remaining unknowns
are then Blender's GPU backend and its app entry point.

The Java glue (`app/src/main/java/org/libsdl/app/*.java`), the Gradle wrapper and
the launcher icons are **verbatim from SDL3 `release-3.4.22`** (`android-project/`
template) and should be re-synced when `SDL3_TAG` changes. Only these files are
port-specific:

```
build.gradle                     AGP 8.9.1
gradle.properties
app/build.gradle                 namespace, ABI, NDK path, SDL3 sync task
app/src/main/AndroidManifest.xml GLES 3.2 feature, BlenderActivity
app/src/main/java/org/blender/android/BlenderActivity.java
app/src/main/cpp/*               the probe
app/src/main/res/values/*        app name / theme
```

## Build locally

1. Cross-compile SDL3 for Android (same tag as the Java glue):

   ```bash
   git clone --depth 1 -b release-3.4.22 https://github.com/libsdl-org/SDL.git sdl3-src
   cmake -S sdl3-src -B sdl3-build -G Ninja \
     -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_SYSTEM_NAME=Android \
     -DCMAKE_ANDROID_NDK="$ANDROID_NDK_HOME" \
     -DCMAKE_ANDROID_ARCH_ABI=arm64-v8a \
     -DCMAKE_ANDROID_API=26 \
     -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
     -DCMAKE_INSTALL_PREFIX=/opt/sdl3-android \
     -DSDL_SHARED=ON -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
   cmake --build sdl3-build --parallel && cmake --install sdl3-build
   ```

2. Build the APK (JDK 17 + Android SDK 35 + NDK r27c):

   ```bash
   export SDL3_DIR=/opt/sdl3-android
   export ANDROID_NDK_HOME=/opt/android-ndk-r27c
   cd android && ./gradlew assembleDebug
   adb install -r app/build/outputs/apk/debug/app-debug.apk
   adb logcat -s blender-probe
   ```

`SDL3_DIR` is also read from `-Psdl3Dir=...` if you prefer a Gradle property.

## Known limits of M1

- Only `arm64-v8a` is built; `minSdk 26`.
- No surface-loss handling: sending the app to the background and back will make
  the probe's EGL surface stale (Blender needs this too, tracked in M4).
- Nothing of Blender is linked yet; the app is ~4 MB and shows a solid colour.

## CI status

`.github/workflows/android-apk.yml` builds this project on every push (fast job,
~4 min on a free runner) and uploads the artifact `blender-android-m1-apk`.
The long Blender cross-build lives in `.github/workflows/android.yml` and is only
triggered on `main` or manually.

First green run: `51751684918`. Two things it caught:

- `android.ndkVersion` must equal the revision at `ANDROID_NDK_HOME`, otherwise
  AGP fails with `[CXX1100]` — `app/build.gradle` now reads `Pkg.Revision` from
  the NDK's `source.properties`.
- SDL 3.4 renamed `SDL_PATCHLEVEL` to `SDL_MICRO_VERSION`; the probe logs the
  linked version through `SDL_GetVersion()` instead of the macros.
