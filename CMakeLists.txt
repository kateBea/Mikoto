#    Copyright 2026 ケイト
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

cmake_minimum_required(VERSION 3.30)

# A phone is not the computer that builds: its triplet says so.
if(VCPKG_TARGET_TRIPLET MATCHES "android")
    include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/Android.cmake")
endif()

# All of these come before project(), where vcpkg selects the manifest features.
option(MIKOTO_ENABLE_NRD "Enable NVIDIA Real-Time Denoisers" ON)
option(MIKOTO_ENABLE_OIDN "Enable Open Image Denoise on Vulkan" ON)
option(MIKOTO_ENABLE_ISPC "Compress textures with Intel's ISPC encoder: fast, and the only one for HDR" ON)
option(MIKOTO_ENABLE_DLSS "Enable NVIDIA DLSS Ray Reconstruction support on Windows Vulkan" ON)

option(MIKOTO_BUILD_EDITOR "Build the Mikoto editor" ON)
option(MIKOTO_ENABLE_PHYSX "Enable the experimental CPU PhysX backend" ON)
option(MIKOTO_ENABLE_BOX2D "Enable Box2D SDK lifecycle support for 2D physics" ON)
option(MIKOTO_ENABLE_BOX3D "Enable Box3D SDK lifecycle support for 3D physics" ON)

# What the editor wants of the engine, before project() lets vcpkg install the libraries for it.
if(MIKOTO_BUILD_EDITOR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/Mikoto-Editor/EngineOptions.cmake")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/Slang.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/DependencyProvider.cmake")
project(MikotoRoot VERSION 1.0)

if(WIN32 AND NOT MSVC)
    message(FATAL_ERROR
        "Mikoto's Windows build requires an MSVC-compatible toolchain. "
        "Selected compiler: ${CMAKE_CXX_COMPILER}. "
        "If you are in CLion, select the Visual Studio toolchain with x64 architecture, "
        "then reset the CMake cache and reload. Do not reuse a MinGW build cache.")
endif()

# C++ language requirements
# MSVC exposes its implemented C++26 features through /std:c++latest. Some
# CMake compiler tables still stop at C++23; supply the missing mapping without
# replacing a native C++26 option when a newer CMake already provides one.
# https://learn.microsoft.com/en-us/cpp/build/reference/std-specify-language-standard-version
# https://cmake.org/cmake/help/latest/prop_tgt/CXX_STANDARD.html
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC"
        AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19.50
        AND NOT DEFINED CMAKE_CXX26_STANDARD_COMPILE_OPTION)
    set(CMAKE_CXX26_STANDARD_COMPILE_OPTION "/std:c++latest")
    set(CMAKE_CXX26_EXTENSION_COMPILE_OPTION "/std:c++latest")
    list(APPEND CMAKE_CXX_COMPILE_FEATURES cxx_std_26)
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Mikoto uses headers, not C++20 named modules. Avoid unnecessary module scans
# and Ninja's stale-dyndep scheduler assertion on incremental builds (See issue #2592).
# Ordinary header dependency tracking remains enabled.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

# Platform-specific settings
if(MSVC)
    message("Target platform Windows")

    # Compile multithreaded
    add_compile_options(/MP)

    # A full link takes about as long as an incremental one here, and has no state from the last one to trip over.
    string(REGEX REPLACE "/INCREMENTAL(:[A-Z]+)?" "/INCREMENTAL:NO" CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO "${CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO}")

    set(CMAKE_MSVC_RUNTIME_LIBRARY
            "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            CACHE STRING "" FORCE)
elseif(ANDROID)
    message("Target platform Android")
    add_compile_options(-Wall)

    # Without what nobody calls.
    add_link_options(-Wl,--gc-sections)
elseif(LINUX)
    message("Target platform Linux")

    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_compile_options(-g3 -Wall)
        if(NOT MIKOTO_USE_VCPKG)
            add_compile_options(-D_GLIBCXX_DEBUG)
        endif()
    else()
        add_compile_options(-O3 -Wall)
    endif()
endif()

# Add engine and applications
option(MIKOTO_BUILD_RUNTIME "Build the standalone game player" ON)
# NVIDIA's crash dumps ( CMake/Aftermath.cmake ). The SDK needs an NVIDIA account to download, so
# it is never fetched: unpack it anywhere and name the folder. https://developer.nvidia.com/nsight-aftermath
set(MIKOTO_AFTERMATH_SDK_ROOT "$ENV{NSIGHT_AFTERMATH_SDK}" CACHE PATH "Folder of the NVIDIA Nsight Aftermath SDK. Empty builds without it")

option(MIKOTO_BUILD_DOCS "Add the targets that write the C++ API reference ( needs Doxygen )" OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/Mikoto/Modules.cmake")

# Add editor
if(MIKOTO_BUILD_EDITOR)
    add_subdirectory(Mikoto-Editor)
endif()

# Add standalone runtime
if(MIKOTO_BUILD_RUNTIME)
    add_subdirectory(Mikoto-Runtime)
endif()

add_subdirectory(Mikoto)

# After the engine, whose PhysX brings Blast's sources
if(MIKOTO_BUILD_EDITOR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/Blast.cmake")
    mikoto_add_blast()

    include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/Distribution.cmake")
endif()

if(MIKOTO_BUILD_DOCS)
    add_subdirectory(Docs)
endif()

# Keep IDE targets flat, including targets configured by dependencies.
set_property(GLOBAL PROPERTY USE_FOLDERS OFF)
