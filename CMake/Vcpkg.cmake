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

# Configure before project(), when the vcpkg toolchain installs the manifest.
set(VCPKG_MANIFEST_MODE ON CACHE BOOL "Use Mikoto's dependency manifest" FORCE)

# The Visual Studio vcpkg distribution nests buildtrees under vcpkg_installed.
# MSVC can exceed MAX_PATH there even with CMake's object-path hashing.
# Keep intermediates short and isolate different build directories/presets.
# They stay out of the repository: an editor that has it open reads new files at
# once, and vcpkg fails when it can't delete one of its own because of that.
if(CMAKE_HOST_WIN32)
    if(DEFINED ENV{LOCALAPPDATA})
        cmake_path(SET mikoto_vcpkg_build_parent NORMALIZE "$ENV{LOCALAPPDATA}/Mikoto/vcpkg")
    else()
        set(mikoto_vcpkg_build_parent "${CMAKE_SOURCE_DIR}/vcpkg")
    endif()
    string(SHA256 mikoto_vcpkg_build_id "${CMAKE_BINARY_DIR}")
    string(SUBSTRING "${mikoto_vcpkg_build_id}" 0 8 mikoto_vcpkg_build_id)
    set(MIKOTO_VCPKG_BUILD_ROOT
        "${mikoto_vcpkg_build_parent}/${mikoto_vcpkg_build_id}"
        CACHE PATH "Short directory for vcpkg intermediate builds")
    set(mikoto_has_buildtrees_override OFF)
    foreach(mikoto_install_option IN LISTS VCPKG_INSTALL_OPTIONS)
        if(mikoto_install_option MATCHES "^--x-buildtrees-root(=|$)")
            set(mikoto_has_buildtrees_override ON)
        endif()
    endforeach()
    if(NOT mikoto_has_buildtrees_override)
        list(APPEND VCPKG_INSTALL_OPTIONS
            "--x-buildtrees-root=${MIKOTO_VCPKG_BUILD_ROOT}")
    endif()
endif()

# Sources and object files of a dependency are several times larger than what it installs, and nothing needs them
# once it is built. The logs stay.
set(mikoto_cleans_buildtrees OFF)
foreach(mikoto_install_option IN LISTS VCPKG_INSTALL_OPTIONS)
    if(mikoto_install_option MATCHES "^--clean-(buildtrees-)?after-build$")
        set(mikoto_cleans_buildtrees ON)
    endif()
endforeach()
if(NOT mikoto_cleans_buildtrees)
    list(APPEND VCPKG_INSTALL_OPTIONS "--clean-buildtrees-after-build")
endif()

list(APPEND VCPKG_OVERLAY_TRIPLETS "${CMAKE_CURRENT_LIST_DIR}/Triplets")
list(REMOVE_DUPLICATES VCPKG_OVERLAY_TRIPLETS)

if(NOT VCPKG_TARGET_TRIPLET)
    if(CMAKE_HOST_WIN32)
        set(VCPKG_TARGET_TRIPLET x64-windows-mikoto CACHE STRING "vcpkg target")
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        set(VCPKG_TARGET_TRIPLET x64-linux-mikoto CACHE STRING "vcpkg target")
    endif()
endif()

if(CMAKE_HOST_WIN32 AND NOT VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-mikoto")
    message(FATAL_ERROR "Use -DVCPKG_TARGET_TRIPLET=x64-windows-mikoto for the Windows build. Mikoto requires the static CRT and dependency settings defined by this triplet.")
endif()

# Everything from vcpkg is linked into the programs, and Slang's libraries are copied by Deployment.cmake. vcpkg's own copy
# fails where it has installed no library that could be copied.
set(VCPKG_APPLOCAL_DEPS OFF CACHE BOOL "Let vcpkg copy libraries beside the programs" FORCE)

# Slang is a feature of the manifest, so that vcpkg leaves it alone where the shipped binaries are used.
if(MKT_BUILD_SLANG)
    list(APPEND VCPKG_MANIFEST_FEATURES source-slang)
else()
    list(REMOVE_ITEM VCPKG_MANIFEST_FEATURES source-slang)
endif()

if(MIKOTO_ENABLE_TRACY_PROFILING)
    list(APPEND VCPKG_MANIFEST_FEATURES profiling)
endif()
list(REMOVE_DUPLICATES VCPKG_MANIFEST_FEATURES)

if(MIKOTO_ENABLE_OPENVDB)
    list(APPEND VCPKG_MANIFEST_FEATURES cloud-authoring)
else()
    list(REMOVE_ITEM VCPKG_MANIFEST_FEATURES cloud-authoring)
endif()
list(REMOVE_DUPLICATES VCPKG_MANIFEST_FEATURES)
