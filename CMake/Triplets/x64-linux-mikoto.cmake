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

set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
include("${CMAKE_CURRENT_LIST_DIR}/mikoto-options.cmake")

# KTX carries Basis Universal, whose SSE 4.1 kernels refuse to compile with AVX on. Some compilers
# turn AVX on by default ( g++-15 on the Ubuntu 26.04 runner ), so start KTX from the plain x86-64 set;
# its ASTC encoder asks for AVX2 itself. Here rather than in mikoto-options.cmake, which every triplet
# hashes.
if(PORT STREQUAL "ktx")
    set(VCPKG_C_FLAGS "${VCPKG_C_FLAGS} -march=x86-64")
    set(VCPKG_CXX_FLAGS "${VCPKG_CXX_FLAGS} -march=x86-64")
endif()

set(VCPKG_HASH_ADDITIONAL_FILES "${CMAKE_CURRENT_LIST_DIR}/mikoto-options.cmake")
