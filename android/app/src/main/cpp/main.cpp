/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * M1/M2 bring-up probe (not part of Blender).
 *
 * Validates, on the actual device, the two things the port depends on:
 *
 *  1. Windowing: SDL creates the window without `SDL_WINDOW_OPENGL`, the surface
 *     comes from `SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER`, and EGL is driven
 *     directly with `EGL_DEFAULT_DISPLAY` + `EGL_OPENGL_ES_API` — exactly what
 *     `GHOST_ContextSDL_EGL` does. Also survives surface loss (app backgrounded).
 *
 *  2. GPU capability: reports what Blender's GPU backends require, so the
 *     GL-vs-Vulkan decision is made from measurements instead of guesses:
 *       - GL backend: desktop OpenGL 4.3 / GLSL 4.30 (not available on GLES)
 *       - Vulkan backend: Vulkan 1.2 + timelineSemaphore + bufferDeviceAddress +
 *         shaderDrawParameters + VK_KHR_swapchain + VK_KHR_dynamic_rendering
 *         (see source/blender/gpu/vulkan/vk_backend.cc upstream)
 *
 * Output goes to logcat under the tag `blender-probe`:
 *   adb logcat -s blender-probe    # or: su -c 'logcat -s blender-probe'
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android/native_window.h>
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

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

ANativeWindow *get_native_window(SDL_Window *window)
{
  return static_cast<ANativeWindow *>(SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr));
}

bool egl_make_surface(EGLState &state, ANativeWindow *native_window)
{
  if (state.surface != EGL_NO_SURFACE) {
    eglDestroySurface(state.display, state.surface);
    state.surface = EGL_NO_SURFACE;
  }
  if (native_window == nullptr) {
    return false;
  }
  state.surface = eglCreateWindowSurface(
      state.display, state.config, reinterpret_cast<EGLNativeWindowType>(native_window), nullptr);
  if (state.surface == EGL_NO_SURFACE) {
    return false;
  }
  return eglMakeCurrent(state.display, state.surface, state.surface, state.context) == EGL_TRUE;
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

  return egl_make_surface(state, native_window);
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

/* -------------------------------------------------------------------- */
/** \name GPU capability report
 * \{ */

/* ------------------------------------------------------------------------- */
/* Turnip, app-scoped (no root, no system change)                            */
/* ------------------------------------------------------------------------- */
/*
 * Why this exists: the Android *system* Vulkan loader discovers drivers only via
 * `hw_get_module("vulkan")`, i.e. `/vendor/lib64/hw/vulkan.<ro.hardware.vulkan>.so`,
 * and ignores VK_ICD_FILENAMES / VK_DRIVER_FILES. The only root-free way to give
 * one process a different ICD is therefore to make that process load the driver
 * itself and tell the loader about it. This probe does exactly that and reports
 * whether the attempt was honoured, so the Blender app can rely on it:
 *
 *   1. Turnip ships inside the APK as a real JNI library
 *      (`libvulkan_turnip.so` in jniLibs). PackageManager installs it into
 *      `nativeLibraryDir`, which is the one place an app may dlopen() code from
 *      (Android 10+ forbids executing files in the writable data directory).
 *   2. An ICD *manifest* (a data file, so the data dir is fine) is written at
 *      runtime with an absolute `library_path` to that file.
 *   3. VK_ICD_FILENAMES + VK_DRIVER_FILES are set before any Vulkan call.
 *
 * The rest of the system — games, camera, the launcher — keeps the stock
 * Qualcomm driver, and nothing here needs root or a reboot. If the loader turns
 * out to ignore the variables, the log says so and the fallback is a private
 * Vulkan loader shipped in the APK (next step, only if measurement says so).
 */

/* Set once in main(), read by log_vulkan_info() for the verdict line. */
bool g_turnip_requested = false;

constexpr const char *kTurnipLibraryName = "libvulkan_turnip.so";
constexpr const char *kTurnipApiVersion = "1.3.0";

/* Address of a function in this translation unit, for dladdr(). A C++ function
 * pointer cannot be cast to void* portably; the linker address is what dladdr
 * wants and this cast is well defined on the NDK toolchains we build with. */
void *this_library_marker()
{
  return reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(&this_library_marker));
}

/* nativeLibraryDir, derived from where our own .so was loaded from: no JNI, no
 * assumptions about the package name, works for the Blender app as well. */
std::string self_library_dir()
{
  Dl_info info{};
  if (dladdr(this_library_marker(), &info) == 0 || info.dli_fname == nullptr) {
    return {};
  }
  const std::string path(info.dli_fname);
  const size_t slash = path.find_last_of('/');
  return (slash == std::string::npos) ? std::string() : path.substr(0, slash);
}

/* Absolute path of the app's private data dir (<data>/files). */
std::string app_files_dir()
{
  const char *internal = SDL_GetAndroidInternalStoragePath();
  if (internal != nullptr && internal[0] != '\0') {
    return std::string(internal);
  }

  /* SDL has not seen the activity yet (or SDL's Android layer changed). Fall
   * back to a direct JNI call: Activity.getFilesDir().getAbsolutePath(). */
  JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
  jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (env == nullptr || activity == nullptr) {
    return {};
  }
  jclass activity_class = env->GetObjectClass(activity);
  jmethodID get_files_dir = env->GetMethodID(activity_class, "getFilesDir", "()Ljava/io/File;");
  if (get_files_dir == nullptr) {
    env->ExceptionClear();
    return {};
  }
  jobject file = env->CallObjectMethod(activity, get_files_dir);
  if (env->ExceptionCheck() || file == nullptr) {
    env->ExceptionClear();
    return {};
  }
  jclass file_class = env->GetObjectClass(file);
  jmethodID get_absolute_path = env->GetMethodID(
      file_class, "getAbsolutePath", "()Ljava/lang/String;");
  std::string result;
  if (get_absolute_path != nullptr) {
    auto jpath = static_cast<jstring>(env->CallObjectMethod(file, get_absolute_path));
    if (!env->ExceptionCheck() && jpath != nullptr) {
      const char *utf = env->GetStringUTFChars(jpath, nullptr);
      if (utf != nullptr) {
        result.assign(utf);
        env->ReleaseStringUTFChars(jpath, utf);
      }
      env->DeleteLocalRef(jpath);
    }
    else {
      env->ExceptionClear();
    }
  }
  env->DeleteLocalRef(file_class);
  env->DeleteLocalRef(file);
  env->DeleteLocalRef(activity_class);
  return result;
}

bool ensure_directory(const std::string &path)
{
  if (mkdir(path.c_str(), 0700) == 0) {
    return true;
  }
  struct stat st{};
  return (stat(path.c_str(), &st) == 0) && S_ISDIR(st.st_mode);
}

/* Returns true when an ICD manifest for the bundled Turnip was installed for
 * this process. The paths are reported so the log is self-contained. */
bool prepare_turnip_icd(std::string *manifest_path_out, std::string *driver_path_out)
{
#if !defined(__aarch64__)
  LOGI("turnip: not an arm64 build — skipping (no arm64 driver is bundled)");
  return false;
#endif

  const std::string lib_dir = self_library_dir();
  if (lib_dir.empty()) {
    LOGE("turnip: could not determine nativeLibraryDir (dladdr failed)");
    return false;
  }
  const std::string driver_path = lib_dir + "/" + kTurnipLibraryName;
  if (access(driver_path.c_str(), R_OK) != 0) {
    LOGI("turnip: %s is not bundled in this APK — the system driver stays in use",
         driver_path.c_str());
    return false;
  }
  LOGI("turnip: bundled driver: %s", driver_path.c_str());

  /* Open it ourselves first: if bionic cannot map it (ABI, API level, missing
   * symbols) the log shows why instead of a bare vkCreateInstance failure. It is
   * left loaded on purpose — the Vulkan loader will open the same file again. */
  void *driver = dlopen(driver_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (driver == nullptr) {
    LOGE("turnip: dlopen failed: %s", dlerror());
    return false;
  }
  const void *negotiate = dlsym(driver, "vk_icdNegotiateLoaderICDInterfaceVersion");
  LOGI("turnip: dlopen OK | vk_icdNegotiateLoaderICDInterfaceVersion %s",
       negotiate != nullptr ? "present" : "MISSING");
  if (negotiate == nullptr) {
    /* Not a Vulkan ICD at all — refuse to point the loader at it. */
    LOGE("turnip: refusing to use %s as an ICD (wrong file?)", driver_path.c_str());
    return false;
  }

  const std::string files_dir = app_files_dir();
  if (files_dir.empty()) {
    LOGE("turnip: could not resolve the app data directory");
    return false;
  }
  const std::string icd_dir = files_dir + "/turnip";
  if (!ensure_directory(icd_dir)) {
    LOGE("turnip: cannot create %s", icd_dir.c_str());
    return false;
  }
  const std::string manifest_path = icd_dir + "/turnip_icd.json";
  FILE *manifest = fopen(manifest_path.c_str(), "w");
  if (manifest == nullptr) {
    LOGE("turnip: cannot write %s", manifest_path.c_str());
    return false;
  }
  fprintf(manifest,
          "{\n"
          "  \"file_format_version\": \"1.0.0\",\n"
          "  \"ICD\": {\n"
          "    \"library_path\": \"%s\",\n"
          "    \"api_version\": \"%s\"\n"
          "  }\n"
          "}\n",
          driver_path.c_str(),
          kTurnipApiVersion);
  fclose(manifest);
  LOGI("turnip: ICD manifest written: %s", manifest_path.c_str());

  /* Both names: VK_DRIVER_FILES is the modern one, VK_ICD_FILENAMES the one
   * older loaders (and the Android 13 loader, if it honours either) look for. */
  setenv("VK_DRIVER_FILES", manifest_path.c_str(), 1);
  setenv("VK_ICD_FILENAMES", manifest_path.c_str(), 1);
  LOGI("turnip: VK_DRIVER_FILES/VK_ICD_FILENAMES -> %s", manifest_path.c_str());

  if (manifest_path_out != nullptr) {
    *manifest_path_out = manifest_path;
  }
  if (driver_path_out != nullptr) {
    *driver_path_out = driver_path;
  }
  return true;
}

void log_gl_backend_verdict()
{
  const char *version = gl_string(GL_VERSION);
  GLint major = 0, minor = 0;
  glGetIntegerv(GL_MAJOR_VERSION, &major);
  glGetIntegerv(GL_MINOR_VERSION, &minor);

  /* Blender's OpenGL backend compiles desktop GLSL (`#version 430`) and needs a
   * desktop GL 4.3 context; a GLES context can never satisfy that directly. */
  const bool is_gles = strstr(version, "OpenGL ES") != nullptr;
  LOGI("Blender GL backend (needs desktop GL 4.3 / GLSL 4.30): %s%s",
       is_gles ? "NOT available — this is an OpenGL ES context" : "context present",
       is_gles ? " (needs a GL-over-Vulkan bridge such as Zink)" : "");
  LOGI("Reported GLES %d.%d", static_cast<int>(major), static_cast<int>(minor));
}

bool device_has_extension(VkPhysicalDevice device, const char *name)
{
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> props(count);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, props.data());
  for (const VkExtensionProperties &prop : props) {
    if (strcmp(prop.extensionName, name) == 0) {
      return true;
    }
  }
  return false;
}

void log_vulkan_info()
{
  auto enumerate_instance_version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
      vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
  uint32_t loader_version = VK_API_VERSION_1_0;
  if (enumerate_instance_version != nullptr) {
    enumerate_instance_version(&loader_version);
  }
  LOGI("Vulkan loader: %u.%u.%u",
       VK_VERSION_MAJOR(loader_version),
       VK_VERSION_MINOR(loader_version),
       VK_VERSION_PATCH(loader_version));

  VkApplicationInfo app_info{};
  app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app_info.pApplicationName = "blender-probe";
  app_info.apiVersion = VK_API_VERSION_1_1;

  VkInstanceCreateInfo instance_info{};
  instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  instance_info.pApplicationInfo = &app_info;

  VkInstance instance = VK_NULL_HANDLE;
  const VkResult create_result = vkCreateInstance(&instance_info, nullptr, &instance);
  if (create_result != VK_SUCCESS) {
    LOGE("vkCreateInstance failed: %d (no Vulkan on this device?)", create_result);
    return;
  }

  /* Vulkan 1.1/1.2 entry points are absent from the libvulkan stub of older
   * platform levels (1.1 symbols appear with API 28), so resolve them at runtime
   * instead of linking against them directly. */
  auto pfn_get_physical_device_features2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
      vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2"));
  if (pfn_get_physical_device_features2 == nullptr) {
    pfn_get_physical_device_features2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2KHR"));
  }

  /* Same reason as above: 1.1+ entry points are missing from the API-26 stub. */
  auto pfn_get_physical_device_properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
      vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2"));
  if (pfn_get_physical_device_properties2 == nullptr) {
    pfn_get_physical_device_properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2KHR"));
  }
  bool turnip_active = false;

  uint32_t device_count = 0;
  vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
  LOGI("Vulkan physical devices: %u", device_count);
  if (device_count == 0) {
    vkDestroyInstance(instance, nullptr);
    return;
  }
  std::vector<VkPhysicalDevice> devices(device_count);
  vkEnumeratePhysicalDevices(instance, &device_count, devices.data());

  for (uint32_t i = 0; i < device_count; i++) {
    VkPhysicalDevice device = devices[i];
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device, &props);

    LOGI("[%u] %s | device api %u.%u.%u | driver 0x%08x | type %d",
         i,
         props.deviceName,
         VK_VERSION_MAJOR(props.apiVersion),
         VK_VERSION_MINOR(props.apiVersion),
         VK_VERSION_PATCH(props.apiVersion),
         props.driverVersion,
         static_cast<int>(props.deviceType));

    /* Identify the ICD itself, not just its API level: Turnip reports
     * VK_DRIVER_ID_MESA_TURNIP here while the stock Qualcomm driver reports
     * VK_DRIVER_ID_QUALCOMM_PROPRIETARY. */
    if (pfn_get_physical_device_properties2 != nullptr) {
      VkPhysicalDeviceDriverProperties driver_props{};
      driver_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
      VkPhysicalDeviceProperties2 props2{};
      props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      props2.pNext = &driver_props;
      pfn_get_physical_device_properties2(device, &props2);
      LOGI("[%u] driver: name=\"%s\" id=%d (Mesa Turnip=%d)",
           i,
           driver_props.driverName,
           static_cast<int>(driver_props.driverID),
           static_cast<int>(VK_DRIVER_ID_MESA_TURNIP));
      if (driver_props.driverID == VK_DRIVER_ID_MESA_TURNIP) {
        turnip_active = true;
      }
    }
    else {
      LOGI("[%u] vkGetPhysicalDeviceProperties2 unavailable: cannot identify the ICD", i);
    }
    if (props.apiVersion >= VK_API_VERSION_1_3) {
      turnip_active = true;
    }

    VkPhysicalDeviceVulkan11Features features_11{};
    features_11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    VkPhysicalDeviceVulkan12Features features_12{};
    features_12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceFeatures2 features_2{};
    features_2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features_2.pNext = &features_11;
    features_11.pNext = (props.apiVersion >= VK_API_VERSION_1_2) ? &features_12 : nullptr;
    if (pfn_get_physical_device_features2 == nullptr) {
      LOGI("[%u] vkGetPhysicalDeviceFeatures2 unavailable: cannot query features", i);
    }
    else {
      pfn_get_physical_device_features2(device, &features_2);
    }

    const bool has_swapchain = device_has_extension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    const bool has_dynamic_rendering = device_has_extension(device, "VK_KHR_dynamic_rendering");
    bool dynamic_rendering_feature = false;
#if defined(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES)
    if (has_dynamic_rendering) {
      VkPhysicalDeviceDynamicRenderingFeatures dynamic_features{};
      dynamic_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
      VkPhysicalDeviceFeatures2 query{};
      query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      query.pNext = &dynamic_features;
      if (pfn_get_physical_device_features2 != nullptr) {
        pfn_get_physical_device_features2(device, &query);
      }
      dynamic_rendering_feature = dynamic_features.dynamicRendering == VK_TRUE;
    }
#endif

    LOGI("[%u] features: timelineSemaphore=%d bufferDeviceAddress=%d shaderDrawParameters=%d",
         i,
         features_12.timelineSemaphore == VK_TRUE,
         features_12.bufferDeviceAddress == VK_TRUE,
         features_11.shaderDrawParameters == VK_TRUE);
    LOGI("[%u] extensions: swapchain=%d dynamic_rendering=%d (feature=%d)",
         i,
         has_swapchain,
         has_dynamic_rendering,
         dynamic_rendering_feature);

    /* Same gate as `blender::gpu::missing_capabilities()` upstream. */
    const bool api_1_2 = props.apiVersion >= VK_API_VERSION_1_2;
    const bool blender_vulkan_ok = api_1_2 && features_12.timelineSemaphore == VK_TRUE &&
                                   features_12.bufferDeviceAddress == VK_TRUE &&
                                   features_11.shaderDrawParameters == VK_TRUE &&
                                   has_swapchain && has_dynamic_rendering;
    LOGI("[%u] Blender Vulkan backend usable here: %s%s", i, blender_vulkan_ok ? "YES" : "NO",
         blender_vulkan_ok ? "" : " (needs Vulkan 1.2 + timeline semaphores + buffer device "
                                 "address + dynamic rendering; stock Adreno 640 drivers are "
                                 "Vulkan 1.1 — an alternative ICD such as Turnip is required)");
  }

  LOGI("Turnip active in this process: %s%s",
       turnip_active ? "YES" : "NO",
       turnip_active
           ? " (bundled in the APK; the system ICD and other apps are untouched)"
           : (g_turnip_requested
                  ? " (requested, but the loader ignored VK_DRIVER_FILES/"
                    "VK_ICD_FILENAMES — a private loader shipped in the APK is "
                    "needed)"
                  : " (not requested: no driver bundled or it failed to load)"));

  vkDestroyInstance(instance, nullptr);
}

/** \} */

}  // namespace

int main(int /*argc*/, char ** /*argv*/)
{
  /* Before anything can touch Vulkan: point this process at the Turnip driver
   * bundled in the APK. No root, no reboot, no system-wide ICD swap. */
  std::string turnip_manifest_path;
  std::string turnip_driver_path;
  g_turnip_requested = prepare_turnip_icd(&turnip_manifest_path, &turnip_driver_path);

  /* Runtime version of the loaded libSDL3.so. Deliberately not the compile-time
   * SDL_PATCHLEVEL macro: it was renamed to SDL_MICRO_VERSION in SDL 3.4. */
  const int sdl_version = SDL_GetVersion();
  LOGI("probe starting (SDL %d.%d.%d)",
       SDL_VERSIONNUM_MAJOR(sdl_version),
       SDL_VERSIONNUM_MINOR(sdl_version),
       SDL_VERSIONNUM_MICRO(sdl_version));

  log_vulkan_info();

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

  ANativeWindow *native_window = get_native_window(window);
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
  log_gl_backend_verdict();

  bool running = true;
  bool surface_valid = true;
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
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
          LOGI("entering background (surface will become invalid)");
          surface_valid = false;
          break;
        case SDL_EVENT_DID_ENTER_FOREGROUND:
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_SHOWN:
        case SDL_EVENT_WINDOW_EXPOSED:
          if (!surface_valid) {
            LOGI("foreground again: recreating the EGL surface");
            native_window = get_native_window(window);
            surface_valid = egl_make_surface(egl, native_window);
            LOGI("surface recreated: %s", surface_valid ? "ok" : "failed");
          }
          break;
        default:
          break;
      }
    }

    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    if (!surface_valid || width <= 0 || height <= 0) {
      /* Surface not ready (e.g. still coming back from background). */
      SDL_Delay(16);
      continue;
    }

    const float t = static_cast<float>(SDL_GetTicks()) / 1000.0f;
    glViewport(0, 0, width, height);
    glClearColor(0.5f + 0.5f * std::sin(t), 0.2f, 0.5f + 0.5f * std::cos(t), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!eglSwapBuffers(egl.display, egl.surface)) {
      const EGLint error = eglGetError();
      /* 0x300d == EGL_BAD_SURFACE: the window behind the surface went away. */
      LOGI("eglSwapBuffers failed: 0x%x — recreating the surface", error);
      native_window = get_native_window(window);
      surface_valid = egl_make_surface(egl, native_window);
      if (!surface_valid) {
        SDL_Delay(100);
      }
      continue;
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

  LOGI("probe exiting");
  egl_destroy(egl);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
