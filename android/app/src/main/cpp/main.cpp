/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * M1 bring-up probe (not part of Blender).
 *
 * This exists to validate the windowing plumbing of the port on a real device
 * *before* any Blender code is involved. It deliberately mirrors the EGL path
 * used by `GHOST_ContextSDL_EGL`:
 *
 *  - SDL creates the window without `SDL_WINDOW_OPENGL` (SDL's own GL support is
 *    never used on Android),
 *  - the native surface is fetched with `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`,
 *  - EGL is initialised directly with `EGL_DEFAULT_DISPLAY` and
 *    `EGL_OPENGL_ES_API`.
 *
 * It also logs the real `GL_VENDOR` / `GL_RENDERER` / `GL_VERSION` strings, which
 * is what decides between the "GL backend" and "Vulkan backend" port routes.
 *
 * Everything is written to logcat (tag `blender-probe`):
 *   adb logcat -s blender-probe
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android/native_window.h>

#include <cmath>
#include <cstdio>

#ifndef EGL_OPENGL_ES3_BIT_KHR
#  define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif

#define PROBE_TAG "blender-probe"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, PROBE_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, PROBE_TAG, __VA_ARGS__)

namespace {

struct EGLState {
  EGLDisplay display = EGL_NO_DISPLAY;
  EGLSurface surface = EGL_NO_SURFACE;
  EGLContext context = EGL_NO_CONTEXT;
  EGLConfig config = nullptr;
  int version_major = 0;
  int version_minor = 0;
};

const char *gl_string(GLenum name)
{
  const GLubyte *value = glGetString(name);
  return value ? reinterpret_cast<const char *>(value) : "<null>";
}

bool egl_create(ANativeWindow *native_window, EGLState &state)
{
  state.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (state.display == EGL_NO_DISPLAY) {
    LOGE("eglGetDisplay(EGL_DEFAULT_DISPLAY) failed: 0x%x", eglGetError());
    return false;
  }

  if (!eglInitialize(state.display, &state.version_major, &state.version_minor)) {
    LOGE("eglInitialize failed: 0x%x", eglGetError());
    return false;
  }
  LOGI("EGL %d.%d", state.version_major, state.version_minor);
  LOGI("EGL_VENDOR   = %s", eglQueryString(state.display, EGL_VENDOR));
  LOGI("EGL_VERSION  = %s", eglQueryString(state.display, EGL_VERSION));

  if (!eglBindAPI(EGL_OPENGL_ES_API)) {
    LOGE("eglBindAPI(EGL_OPENGL_ES_API) failed: 0x%x", eglGetError());
    return false;
  }

  const EGLint config_attribs[] = {
      EGL_SURFACE_TYPE,
      EGL_WINDOW_BIT,
      EGL_RENDERABLE_TYPE,
      EGL_OPENGL_ES3_BIT_KHR,
      EGL_RED_SIZE,
      8,
      EGL_GREEN_SIZE,
      8,
      EGL_BLUE_SIZE,
      8,
      EGL_NONE,
  };
  EGLint num_config = 0;
  if (!eglChooseConfig(state.display, config_attribs, &state.config, 1, &num_config) ||
      num_config != 1)
  {
    LOGE("eglChooseConfig found %d configs: 0x%x", num_config, eglGetError());
    return false;
  }

  const EGLint context_attribs[] = {
      EGL_CONTEXT_CLIENT_VERSION,
      3,
#ifdef EGL_CONTEXT_MINOR_VERSION_KHR
      EGL_CONTEXT_MINOR_VERSION_KHR,
      2,
#endif
      EGL_NONE,
  };
  state.context = eglCreateContext(state.display, state.config, EGL_NO_CONTEXT, context_attribs);
  if (state.context == EGL_NO_CONTEXT) {
    LOGE("eglCreateContext(GLES 3.2) failed: 0x%x", eglGetError());
    return false;
  }

  state.surface = eglCreateWindowSurface(
      state.display, state.config, reinterpret_cast<EGLNativeWindowType>(native_window), nullptr);
  if (state.surface == EGL_NO_SURFACE) {
    LOGE("eglCreateWindowSurface failed: 0x%x", eglGetError());
    return false;
  }

  if (!eglMakeCurrent(state.display, state.surface, state.surface, state.context)) {
    LOGE("eglMakeCurrent failed: 0x%x", eglGetError());
    return false;
  }
  return true;
}

void egl_destroy(EGLState &state)
{
  if (state.display == EGL_NO_DISPLAY) {
    return;
  }
  eglMakeCurrent(state.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (state.surface != EGL_NO_SURFACE) {
    eglDestroySurface(state.display, state.surface);
  }
  if (state.context != EGL_NO_CONTEXT) {
    eglDestroyContext(state.display, state.context);
  }
  eglTerminate(state.display);
}

}  // namespace

int main(int /*argc*/, char ** /*argv*/)
{
  /* Runtime version of the loaded libSDL3.so. Deliberately not the compile-time
   * SDL_PATCHLEVEL macro: it was renamed to SDL_MICRO_VERSION in SDL 3.4. */
  const int sdl_version = SDL_GetVersion();
  LOGI("M1 probe starting (SDL %d.%d.%d)",
       SDL_VERSIONNUM_MAJOR(sdl_version),
       SDL_VERSIONNUM_MINOR(sdl_version),
       SDL_VERSIONNUM_MICRO(sdl_version));

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    LOGE("SDL_Init(SDL_INIT_VIDEO) failed: %s", SDL_GetError());
    return 1;
  }
  LOGI("SDL video driver: %s", SDL_GetCurrentVideoDriver());

  /* NOTE: no `SDL_WINDOW_OPENGL` here on purpose: Android gets its surface from
   * the activity and EGL is driven by us, exactly like the port does. */
  SDL_Window *window = SDL_CreateWindow("Blender probe", 1280, 720, SDL_WINDOW_RESIZABLE);
  if (window == nullptr) {
    LOGE("SDL_CreateWindow failed: %s", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  ANativeWindow *native_window = static_cast<ANativeWindow *>(SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr));
  if (native_window == nullptr) {
    LOGE("No ANativeWindow: SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER is null");
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  LOGI("ANativeWindow = %p", static_cast<void *>(native_window));

  EGLState egl;
  if (!egl_create(native_window, egl)) {
    egl_destroy(egl);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  LOGI("GL_VENDOR    = %s", gl_string(GL_VENDOR));
  LOGI("GL_RENDERER  = %s", gl_string(GL_RENDERER));
  LOGI("GL_VERSION   = %s", gl_string(GL_VERSION));
  LOGI("GLSL_VERSION = %s", gl_string(GL_SHADING_LANGUAGE_VERSION));

  GLint gles_major = 0, gles_minor = 0;
  glGetIntegerv(GL_MAJOR_VERSION, &gles_major);
  glGetIntegerv(GL_MINOR_VERSION, &gles_minor);
  LOGI("Reported GLES %d.%d", gles_major, gles_minor);
  if (gles_major < 3 || (gles_major == 3 && gles_minor < 2)) {
    LOGE("Device exposes less than GLES 3.2; Blender's GL backend needs the 3.2 feature set.");
  }

  bool running = true;
  Uint64 last_log = SDL_GetTicks();
  Uint64 frames = 0;

  while (running) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
          running = false;
          break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
          LOGI("pixel size changed: %dx%d", event.window.data1, event.window.data2);
          break;
        default:
          break;
      }
    }

    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    if (width <= 0 || height <= 0) {
      /* Surface not ready yet (e.g. still coming back from background). */
      SDL_Delay(16);
      continue;
    }

    const float t = static_cast<float>(SDL_GetTicks()) / 1000.0f;
    glViewport(0, 0, width, height);
    glClearColor(0.5f + 0.5f * std::sin(t), 0.2f, 0.5f + 0.5f * std::cos(t), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!eglSwapBuffers(egl.display, egl.surface)) {
      LOGE("eglSwapBuffers failed: 0x%x", eglGetError());
      break;
    }

    frames++;
    const Uint64 now = SDL_GetTicks();
    if (now - last_log >= 2000) {
      LOGI("%llu frames in %llu ms (%.1f fps), surface %dx%d",
           static_cast<unsigned long long>(frames),
           static_cast<unsigned long long>(now - last_log),
           static_cast<double>(frames) * 1000.0 / static_cast<double>(now - last_log),
           width,
           height);
      frames = 0;
      last_log = now;
    }
  }

  LOGI("M1 probe exiting");
  egl_destroy(egl);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
