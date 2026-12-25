# SPDX-FileCopyrightText: 2025 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Libraries configuration for Android.

# Android is always cross-compiled. The NDK provides the toolchain.
# Build with:
#   cmake -B build_android \
#     -DCMAKE_SYSTEM_NAME=Android \
#     -DCMAKE_ANDROID_NDK=/path/to/ndk \
#     -DCMAKE_ANDROID_ARCH_ABI=arm64-v8a \
#     -DCMAKE_ANDROID_API=26 \
#     -DWITH_GHOST_SDL=ON \
#     -DWITH_OPENGL_BACKEND=ON \
#     -DWITH_CYCLES=OFF \
#     -DWITH_PYTHON=OFF \
#     -DWITH_AUDASPACE=OFF \
#     ..
#   cmake --build build_android

# Android minimum API level.
# NOTE: the `DEFINED` guard matters. When the API level is only passed through
# the legacy NDK variables (`ANDROID_PLATFORM=android-33`), `CMAKE_ANDROID_API`
# can be empty, and CMake compares a non-numeric/empty value as 0 for `LESS`,
# which would wrongly trigger the error below.
if(DEFINED CMAKE_ANDROID_API AND CMAKE_ANDROID_API LESS 26)
  message(FATAL_ERROR "Android API level 26 (Android 8.0) or higher is required.")
endif()

# Only arm64-v8a is supported for now.
if(NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
  message(WARNING
    "Only arm64-v8a is tested. "
    "CMAKE_ANDROID_ARCH_ABI=${CMAKE_ANDROID_ARCH_ABI} may not work."
  )
endif()

# --------------------------------------------------------------------------
# Force SDL backend for windowing.
# Android has no native X11/Wayland/Win32, SDL is the only option.
set(WITH_GHOST_SDL ON CACHE BOOL "" FORCE)
set(WITH_GHOST_X11 OFF CACHE BOOL "" FORCE)
set(WITH_GHOST_WAYLAND OFF CACHE BOOL "" FORCE)

# --------------------------------------------------------------------------
# Force OpenGL ES backend via EGL (no desktop GL on Android).
set(WITH_OPENGL_BACKEND ON CACHE BOOL "" FORCE)

# Vulkan is available on Android 7+ but the Blender Vulkan backend is
# still in development. Enable at your own risk.
# set(WITH_VULKAN_BACKEND ON CACHE BOOL "" FORCE)

# --------------------------------------------------------------------------
# Disable features that don't make sense on Android initially.
# These can be re-enabled as dependencies are ported.

set(WITH_CYCLES OFF CACHE BOOL "" FORCE)
set(WITH_CYCLES_STANDALONE OFF CACHE BOOL "" FORCE)
set(WITH_CYCLES_HYDRA_RENDER_DELEGATE OFF CACHE BOOL "" FORCE)

set(WITH_PYTHON OFF CACHE BOOL "" FORCE)
set(WITH_PYTHON_MODULE OFF CACHE BOOL "" FORCE)

set(WITH_AUDASPACE OFF CACHE BOOL "" FORCE)
set(WITH_OPENAL OFF CACHE BOOL "" FORCE)
set(WITH_SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(WITH_JACK OFF CACHE BOOL "" FORCE)
set(WITH_PULSEAUDIO OFF CACHE BOOL "" FORCE)
set(WITH_WASAPI OFF CACHE BOOL "" FORCE)
set(WITH_COREAUDIO OFF CACHE BOOL "" FORCE)

set(WITH_FFMPEG OFF CACHE BOOL "" FORCE)

set(WITH_OPENVDB OFF CACHE BOOL "" FORCE)
set(WITH_EMBREE OFF CACHE BOOL "" FORCE)
set(WITH_NANOVDB OFF CACHE BOOL "" FORCE)
set(WITH_OPENCOLORIO OFF CACHE BOOL "" FORCE)
set(WITH_OPENIMAGEDENOISE OFF CACHE BOOL "" FORCE)
set(WITH_OPENSUBDIV OFF CACHE BOOL "" FORCE)
set(WITH_OPENPGL OFF CACHE BOOL "" FORCE)
set(WITH_XR_OPENXR OFF CACHE BOOL "" FORCE)

# Optional dependencies that have no arm64-android provider yet. They are ON by
# default in the root CMakeLists, and unlike the platform_unix.cmake path nothing
# turns them off when the package is missing -- the consumer just fails on a
# missing header (e.g. `manifold/manifold.h`, `openjpeg.h`, `webp/...`).
set(WITH_MANIFOLD OFF CACHE BOOL "" FORCE)
set(WITH_IMAGE_OPENJPEG OFF CACHE BOOL "" FORCE)
set(WITH_IMAGE_WEBP OFF CACHE BOOL "" FORCE)

set(WITH_BOOST OFF CACHE BOOL "" FORCE)
set(WITH_USD OFF CACHE BOOL "" FORCE)
set(WITH_ALEMBIC OFF CACHE BOOL "" FORCE)
set(WITH_MATERIALX OFF CACHE BOOL "" FORCE)
set(WITH_HYDRA OFF CACHE BOOL "" FORCE)

set(WITH_BULLET OFF CACHE BOOL "" FORCE)
set(WITH_MOD_FLUID OFF CACHE BOOL "" FORCE)
set(WITH_MOD_OCEANSIM OFF CACHE BOOL "" FORCE)

set(WITH_TBB OFF CACHE BOOL "" FORCE)
set(WITH_POTRACE OFF CACHE BOOL "" FORCE)
set(WITH_HARU OFF CACHE BOOL "" FORCE)

set(WITH_INTERNATIONAL OFF CACHE BOOL "" FORCE)
set(WITH_INPUT_IME OFF CACHE BOOL "" FORCE)
set(WITH_INPUT_NDOF OFF CACHE BOOL "" FORCE)

set(WITH_COMPILER_ASAN OFF CACHE BOOL "" FORCE)
set(WITH_CPU_CHECK OFF CACHE BOOL "" FORCE)
set(WITH_HEADLESS OFF CACHE BOOL "" FORCE)

# --------------------------------------------------------------------------
# Android cross-build host tools.
# The `makesdna`/`makesrna`/`datatoc`/`shader_tool` executables generate
# source at build time. They are cross-compiled for Android here, which is
# wrong: an Android ELF binary cannot run on the build host. When provided,
# BLENDER_HOST_TOOLS_DIR points at natively built versions (with the same
# basenames) that the custom commands call instead of the target-built ones.
#
# Build the host tools once on Windows with:
#   make.bat 2026 x64 ninja nobuild builddir D:\blender\build_windows
#   ninja -C D:\blender\build_windows datatoc makesdna makesrna shader_tool
set(BLENDER_HOST_TOOLS_DIR "" CACHE STRING "Directory of natively built Blender host tools (datatoc, makesdna, makesrna, shader_tool).")

# Android has no "native" build: every executable produced by this build tree is
# an Android ELF and cannot be executed on the build host. Fail early with an
# actionable message instead of letting the build die much later inside a custom
# command (the symptom is a bare "Exec format error" from `datatoc`/`makesdna`).
if(NOT BLENDER_HOST_TOOLS_DIR)
  message(FATAL_ERROR
    "BLENDER_HOST_TOOLS_DIR is not set. Building for Android requires natively "
    "built host tools (datatoc, makesdna, makesrna, shader_tool) because the "
    "cross-compiled ones cannot run on the build machine.\n"
    "Build them first, e.g.:\n"
    "  cmake -S blender -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Release \\\n"
    "        -DWITH_PYTHON=OFF -DWITH_CYCLES=OFF ...\n"
    "  ninja -C build-host datatoc makesdna makesrna shader_tool\n"
    "then configure the Android build with "
    "-DBLENDER_HOST_TOOLS_DIR=<abs-path-to>/build-host/bin")
endif()

# --------------------------------------------------------------------------
# Build-time Python interpreter.
# `platform_unix.cmake` only sets `PYTHON_EXECUTABLE` in the `else()` branch of
# `if(WITH_PYTHON)`. Android always builds without the Python API, yet Blender's
# custom commands still invoke `.py` generators through `${PYTHON_EXECUTABLE}`
# (discover_nodes.py, generate_datamodels.py, ...). Leaving it unset makes the
# commands run the script file directly, which only works by accident on Linux
# (via the shebang) and fails outright on Windows.
if(NOT WITH_PYTHON AND NOT PYTHON_EXECUTABLE)
  find_program(PYTHON_EXECUTABLE NAMES python3 python)
  if(NOT PYTHON_EXECUTABLE)
    message(FATAL_ERROR
      "A Python 3 interpreter is required at build time to run Blender's "
      "code-generation scripts (WITH_PYTHON=OFF builds still need it).")
  endif()
  message(STATUS "Build-time Python interpreter: ${PYTHON_EXECUTABLE}")
endif()

# Create a native tool target for the code-generation executables
# (`makesdna`, `makesrna`, `datatoc`, `shader_tool` refer to themselves in
# add_custom_command via $<TARGET_FILE:...>). When cross-compiling for Android
# an Android ELF binary cannot run on the host, so if BLENDER_HOST_TOOLS_DIR is
# set they resolve to the natively built host executables instead of being
# cross-compiled. For an IMPORTED executable $<TARGET_FILE:> resolves to
# IMPORTED_LOCATION.
macro(add_blender_host_tool _blender_tool_name)
  if(BLENDER_HOST_TOOLS_DIR)
    # The cross-compiled target has no executable suffix (CMAKE_EXECUTABLE_SUFFIX
    # is empty for Android), but the host tools run on the build host. Prefer
    # the `.exe` form on Windows and the bare name on Linux/macOS.
    set(_blender_host_tool_path "${BLENDER_HOST_TOOLS_DIR}/${_blender_tool_name}.exe")
    if(NOT EXISTS "${_blender_host_tool_path}")
      set(_blender_host_tool_path "${BLENDER_HOST_TOOLS_DIR}/${_blender_tool_name}")
    endif()
    if(NOT EXISTS "${_blender_host_tool_path}")
      message(FATAL_ERROR "Host tool not found: ${_blender_host_tool_path}")
    endif()
    add_executable(${_blender_tool_name} IMPORTED GLOBAL)
    set_target_properties(${_blender_tool_name} PROPERTIES IMPORTED_LOCATION "${_blender_host_tool_path}")
    message(STATUS "Using prebuilt host tool ${_blender_tool_name}: ${_blender_host_tool_path}")
  else()
    add_executable(${_blender_tool_name} ${ARGN})
  endif()
endmacro()

if(BLENDER_HOST_TOOLS_DIR)
  message(STATUS "Using host tools from: ${BLENDER_HOST_TOOLS_DIR}")

  # The host tools may be dynamically linked against external libraries.
  # Expose their bin/lib folders on the PATH (Windows) or LD_LIBRARY_PATH
  # (Linux/macOS) used by the generation custom commands (PLATFORM_ENV_BUILD).
  # Semi-colons must be escaped so the value stays a single argument to
  # `cmake -E env`.
  if(WIN32)
    set(_host_win_libdir "${CMAKE_SOURCE_DIR}/lib/windows_x64")
    file(GLOB _host_dirs "${_host_win_libdir}/*/bin" "${_host_win_libdir}/*/lib")
    list(JOIN _host_dirs "\\;" _host_path_literal)
    set(PLATFORM_ENV_BUILD "PATH=${_host_path_literal}")
    unset(_host_dirs)
    unset(_host_path_literal)
    unset(_host_win_libdir)
  else()
    # On Linux the host tools are built natively and statically-linked where
    # possible; if they are dynamic, point LD_LIBRARY_PATH at their build dir.
    set(_host_path_literal "${BLENDER_HOST_TOOLS_DIR}")
    set(PLATFORM_ENV_BUILD "LD_LIBRARY_PATH=${_host_path_literal}")
    unset(_host_path_literal)
  endif()
endif()

# --------------------------------------------------------------------------
# The NDK toolchain restricts find_* searches to its own sysroot by setting
# CMAKE_FIND_ROOT_PATH_MODE_* to ONLY. That re-roots any external absolute
# paths (CMAKE_PREFIX_PATH, EPOXY_ROOT_DIR) into the sysroot and thus hides
# our vcpkg cross-compiled libraries. Allow searching both the sysroot and
# the vcpkg install dir so find_package/find_library can locate them.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

# --------------------------------------------------------------------------
# SDL3 library setup.
# On Android, SDL3 provides the native glue (SDL_android_main, etc.).
# The SDL3 library must be pre-built for Android or provided as a CMake
# find_package target.

# SDL3 can be built as part of the dependency build or provided externally.
# Example: use vcpkg or build SDL3 with Android NDK separately.
if(NOT TARGET SDL3::SDL3)
  find_package(SDL3 CONFIG REQUIRED)
endif()

# `WITH_SDL` is the switch that populates the `bf::dependencies::optional::sdl`
# interface target in `build_files/cmake/platform/dependency_targets.cmake`, and
# GHOST links exactly that target. Without it the target is empty and every
# `#include "SDL3/SDL.h"` in GHOST fails, even though SDL3::SDL3 was found here.
set(WITH_SDL ON CACHE BOOL "" FORCE)

# Belt and braces, twice over: `WITH_SDL` alone has been observed *not* to be
# enough (GHOST still failed on `SDL3/SDL.h` while `find_package(SDL3)` resolved),
# and `INTERFACE_INCLUDE_DIRECTORIES` on `SDL3::SDL3` is EMPTY in SDL 3.4 — the
# include directories live on `SDL3::Headers`, and `SDL3::SDL3` is only an
# interface that links to the shared library. So: collect the directory from every
# source that might have it, verify with `EXISTS` that it really contains
# `SDL3/SDL.h`, and then put it on every target in the build.
set(_sdl3_include_dirs "")
foreach(_sdl3_target SDL3::Headers SDL3::SDL3 SDL3::SDL3-shared SDL3::SDL3-static)
  if(TARGET ${_sdl3_target})
    get_target_property(_sdl3_target_dirs ${_sdl3_target} INTERFACE_INCLUDE_DIRECTORIES)
    if(_sdl3_target_dirs)
      list(APPEND _sdl3_include_dirs ${_sdl3_target_dirs})
    endif()
  endif()
endforeach()
if(SDL3_INCLUDE_DIRS)
  list(APPEND _sdl3_include_dirs ${SDL3_INCLUDE_DIRS})
endif()
# NOTE: `find_package(X CONFIG)` sets `X_DIR` to the *config file's* directory
# (<prefix>/lib/cmake/SDL3), not to the install prefix, so `SDL3_DIR/include`
# points nowhere. Reverse it from the config directory as well.
list(APPEND _sdl3_include_dirs
  "${SDL3_DIR}/../../../include"
  "${SDL3_DIR}/include"
)
if(DEFINED ENV{SDL3_DIR})
  list(APPEND _sdl3_include_dirs "$ENV{SDL3_DIR}/include")
endif()
foreach(_sdl3_prefix ${CMAKE_PREFIX_PATH})
  list(APPEND _sdl3_include_dirs "${_sdl3_prefix}/include")
endforeach()

set(_sdl3_valid_include_dirs "")
foreach(_sdl3_candidate ${_sdl3_include_dirs})
  if(EXISTS "${_sdl3_candidate}/SDL3/SDL.h")
    list(APPEND _sdl3_valid_include_dirs "${_sdl3_candidate}")
  else()
    message(STATUS "SDL3 candidate include dir without SDL3/SDL.h (ignored): ${_sdl3_candidate}")
  endif()
endforeach()
if(_sdl3_valid_include_dirs)
  list(REMOVE_DUPLICATES _sdl3_valid_include_dirs)
  include_directories(SYSTEM ${_sdl3_valid_include_dirs})
  message(STATUS "SDL3 include directories: ${_sdl3_valid_include_dirs}")
else()
  message(FATAL_ERROR
    "No directory containing SDL3/SDL.h was found. Set SDL3_DIR to the SDL3 "
    "install prefix (it must contain include/SDL3/SDL.h).")
endif()

if(TARGET bf_deps_optional_sdl AND TARGET SDL3::SDL3)
  # `dependency_targets.cmake` only fills this in `if(WITH_SDL)`; do it again here
  # so GHOST gets SDL3's include dirs and libraries through the target it links.
  target_link_libraries(bf_deps_optional_sdl INTERFACE SDL3::SDL3)
endif()

# --------------------------------------------------------------------------
# EGL and OpenGL ES are provided by the Android NDK.
# No additional find_package needed - they are part of the NDK sysroot.

# The epoxy library (GL/EGL loader) must be cross-compiled for Android.
# libepoxy ships no CMake config, so use Blender's own FindEpoxy module.
# Point EPOXY_ROOT_DIR at the vcpkg triplet install dir (set in build_android.ps1).
find_package(Epoxy REQUIRED)

# --------------------------------------------------------------------------
# Mandatory "modern" dependencies.
# These are always required by Blender's build system and ship CMake config
# files (fmt::fmt, OpenEXR::OpenEXR, OpenImageIO::OpenImageIO,
# OpenColorIO::OpenColorIO). build_files/cmake/platform/dependency_targets.cmake
# creates ALIAS targets to them unconditionally, so they MUST be found here.
# Cross-compile them for arm64-android with vcpkg and point CMAKE_PREFIX_PATH
# at the vcpkg triplet install dir (done in build_android.ps1):
#   vcpkg install fmt openexr opencolorio openimageio --triplet arm64-android
find_package(fmt REQUIRED CONFIG)
find_package(OpenEXR REQUIRED CONFIG)
find_package(OpenImageIO REQUIRED CONFIG)
find_package(OpenColorIO REQUIRED CONFIG)

# --------------------------------------------------------------------------
# Remaining mandatory dependencies whose link targets are referenced
# unconditionally by dependency_targets.cmake. Each must be cross-compiled
# for arm64-android with vcpkg (and located via CMAKE_PREFIX_PATH):
#   vcpkg install eigen3 freetype brotli zlib zstd libpng libjpeg-turbo \
#     --triplet arm64-android
find_package(Eigen3 REQUIRED CONFIG)

find_package(Freetype REQUIRED)
find_package(Brotli REQUIRED)

find_package(ZLIB REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(Zstd REQUIRED)

# --------------------------------------------------------------------------
# Compiler flags for Android.
add_definitions(-DANDROID -D__ANDROID__)

# Android uses `posix_memalign` instead of `aligned_alloc`.
add_definitions(-DHAVE_POSIX_MEMALIGN)

# Disable execinfo (not available on Bionic libc).
add_definitions(-DHAVE_EXECINFO_H=0)

# --------------------------------------------------------------------------
# Linker flags.
# Android needs the log, android, and EGL/GLESv3 libraries.
list(APPEND PLATFORM_LINKLIBS
  log
  android
  EGL
  GLESv3
)

# --------------------------------------------------------------------------
# Override system paths detection.
# On Android, there is no "system" Python/FFmpeg/etc.
# Everything is cross-compiled.

macro(find_package_wrapper)
  # On Android, we don't use system libraries.
  # Dependencies must be cross-compiled and provided via CMake find_package.
  find_package(${ARGV})
endmacro()

function(print_found_status lib_name lib_path)
  if(FIRST_RUN)
    if(lib_path)
      message(STATUS "Found ${lib_name}: ${lib_path}")
    else()
      message(WARNING "Could NOT find ${lib_name}")
    endif()
  endif()
endfunction()