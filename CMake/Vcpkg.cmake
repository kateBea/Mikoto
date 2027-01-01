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

# A vcpkg of one's own compiles in its own folder. The copy that comes with Visual Studio can't write to its folder
# and would compile below the build folder, where MSVC exceeds MAX_PATH even with CMake's hashing of object paths. It
# gets a short place beside vcpkg's other files instead, one for each build folder.
cmake_path(SET mikoto_vcpkg_bundle NORMALIZE "${CMAKE_TOOLCHAIN_FILE}/../../../vcpkg-bundle.json")
set(mikoto_vcpkg_is_read_only OFF)
if(EXISTS "${mikoto_vcpkg_bundle}")
    file(READ "${mikoto_vcpkg_bundle}" mikoto_vcpkg_bundle_settings)
    string(JSON mikoto_vcpkg_is_read_only ERROR_VARIABLE mikoto_vcpkg_bundle_error
        GET "${mikoto_vcpkg_bundle_settings}" readonly)
endif()

# The cache keeps the options of the last configuration. Older ones name a folder of Mikoto's.
list(FILTER VCPKG_INSTALL_OPTIONS EXCLUDE REGEX "^--x-buildtrees-root=.*/Mikoto/vcpkg/")

if(CMAKE_HOST_WIN32 AND mikoto_vcpkg_is_read_only AND DEFINED ENV{LOCALAPPDATA}
    AND NOT VCPKG_INSTALL_OPTIONS MATCHES "--x-buildtrees-root")
    string(SHA256 mikoto_vcpkg_build_id "${CMAKE_BINARY_DIR}")
    string(SUBSTRING "${mikoto_vcpkg_build_id}" 0 8 mikoto_vcpkg_build_id)
    cmake_path(SET mikoto_vcpkg_buildtrees NORMALIZE "$ENV{LOCALAPPDATA}/vcpkg/buildtrees/${mikoto_vcpkg_build_id}")
    list(APPEND VCPKG_INSTALL_OPTIONS "--x-buildtrees-root=${mikoto_vcpkg_buildtrees}")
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

if(CMAKE_HOST_WIN32 AND NOT VCPKG_TARGET_TRIPLET MATCHES "^(x64-windows|arm64-android)-mikoto$")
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
