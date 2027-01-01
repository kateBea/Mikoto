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

set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Android)

# The oldest Android a game runs on is 9: also in CMake/Android.cmake and in the manifest of a game ( AndroidPackage.cc ).
set(VCPKG_CMAKE_SYSTEM_VERSION 28)
set(VCPKG_MAKE_BUILD_TRIPLET "--host=aarch64-linux-android")
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DANDROID_ABI=arm64-v8a)
set(VCPKG_BUILD_TYPE release)

# SDL's Java part loads SDL as a library of its own.
if(PORT STREQUAL "sdl3")
    set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()

# ImPlot includes ImGui's font types in its ABI, as in mikoto-options.cmake. The rest of that file is for debug builds
# and for the shader compiler, which phones have neither of.
if(PORT STREQUAL "implot")
    set(VCPKG_C_FLAGS "-DIMGUI_USE_WCHAR32")
    set(VCPKG_CXX_FLAGS "-DIMGUI_USE_WCHAR32")
endif()
