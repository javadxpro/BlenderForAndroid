# SPDX-FileCopyrightText: 2025 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Native side of the M1 probe APK. Produces `libmain.so`, which SDLActivity
# dlopen()s and calls `SDL_main` in (see SDLActivity.getMainSharedObject() /
# getMainFunction()).

cmake_minimum_required(VERSION 3.18)

project(blender_android_probe C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SDL3 is cross-compiled out of band; `SDL3_DIR` is passed by Gradle as an
# absolute install prefix. The NDK toolchain restricts find_package() searches to
# its own sysroot by default, so allow the external prefix too.
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

if(NOT SDL3_DIR)
  message(FATAL_ERROR
    "SDL3_DIR is not set. Pass -DSDL3_DIR=<SDL3 arm64-android install prefix>.")
endif()
find_package(SDL3 REQUIRED CONFIG)
message(STATUS "Using SDL3 from: ${SDL3_DIR}")

add_library(main SHARED main.cpp)

target_link_libraries(main PRIVATE
  SDL3::SDL3
  EGL
  GLESv3
  vulkan   # NDK ships libvulkan.so; used for the capability report
  android
  log
  dl       # dladdr() for nativeLibraryDir, dlopen() to validate the bundled ICD
)

# Keep the symbol visibility simple: SDLActivity resolves `SDL_main` by dlsym.
set_target_properties(main PROPERTIES
  C_VISIBILITY_PRESET default
  CXX_VISIBILITY_PRESET default
)
