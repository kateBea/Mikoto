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

# A shared library, whatever the triplet says ( Triplets/mikoto-options.cmake asks for it ). Link-time optimization then
# ends with Slang's own link instead of making every link of the engine slow. And mimalloc stays inside: Slang replaces the
# global new and delete with it, which the engine does with its own.
vcpkg_check_linkage(ONLY_DYNAMIC_LIBRARY)
vcpkg_from_git(OUT_SOURCE_PATH SOURCE_PATH
    URL https://github.com/shader-slang/slang.git
    REF b657bfa7263315a1e9da6777027cfa59f603987e)
include("${CMAKE_CURRENT_LIST_DIR}/FixIncludeSourceLocation.cmake")
mikoto_fix_slang_include_source_location("${SOURCE_PATH}")
# git archives omit submodules. Fetch the exact gitlinks from v2026.24.2,
# using vcpkg's download cache rather than running git during configuration.
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/richgel999/miniz.git REF 6ef6c68f4fcbb8287aa8edf9c6670804932f41c6)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/miniz")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/lz4/lz4.git REF 7f71be01f2c6f6b2c3cddb67eef8c38eab12ffd4)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/lz4")
# slang-fiddle generates compiler sources and embeds Lua's implementation.
# It needs Slang's exact Lua checkout, even with standalone Slang tools disabled.
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/lua/lua.git REF 3fe7be956f23385aa1950dc31e2f25127ccfc0ea)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/lua")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/martinus/unordered_dense.git REF 73f3cbb237e84d483afafc743f1f14ec53e12314)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/unordered_dense")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/swiftlang/swift-cmark.git REF 924936d0427cb25a61169739a7660230bffa6ea6)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/cmark")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/fastfloat/fast_float.git REF e0b53eaf63c6d00e0725788ef1dbb759aa321d79)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/fast_float")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/microsoft/mimalloc.git REF 2406cc5f3ab6d6e54fe560cdd66fa46eee775312)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/mimalloc")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/KhronosGroup/SPIRV-Headers.git REF 127dc5fe0939f6669466a0ccef816f8b1f6c70fd)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/spirv-headers")
vcpkg_from_git(OUT_SOURCE_PATH DEP_SOURCE
    URL https://github.com/bkaradzic/metal-cpp.git REF a63bd172ddcba73a3d87ca32032b66ad41ddb9a6)
file(COPY "${DEP_SOURCE}/" DESTINATION "${SOURCE_PATH}/external/metal-cpp")
file(WRITE "${SOURCE_PATH}/cmake/slang_git_version" "v${VERSION}\n")
# vcpkg asks for shared libraries everywhere in a dynamic port. Only Slang is one: what it uses goes into it, and has no
# file of its own that would have to lie beside the editor.
vcpkg_replace_string("${SOURCE_PATH}/CMakeLists.txt" "project(slang VERSION"
    "set(BUILD_SHARED_LIBS OFF CACHE BOOL \"\" FORCE)\nproject(slang VERSION")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/MikotoRuntime.cmake" DESTINATION "${SOURCE_PATH}")
file(APPEND "${SOURCE_PATH}/CMakeLists.txt" "\ninclude(MikotoRuntime.cmake)\n")
set(MIKOTO_SLANG_OPTIONS "")
foreach(feature IN ITEMS DXIL GFX SLANGD SLANGC SLANGI SLANGRT SLANG_GLSLANG TESTS
    EXAMPLES SLANG_RHI REPLAYER SLANG_PROXY CUDA OPTIX NVAPI AFTERMATH)
    list(APPEND MIKOTO_SLANG_OPTIONS "-DSLANG_ENABLE_${feature}=OFF")
endforeach()
# Upstream uses mimalloc on Windows, whose own allocator is the slow one.
set(MIKOTO_SLANG_MIMALLOC OFF)
if(VCPKG_TARGET_IS_WINDOWS)
    set(MIKOTO_SLANG_MIMALLOC ON)
endif()
vcpkg_cmake_configure(SOURCE_PATH "${SOURCE_PATH}" OPTIONS
    ${MIKOTO_SLANG_OPTIONS}
    -DSLANG_LIB_TYPE=SHARED -DSLANG_ENABLE_RELEASE_LTO=ON -DSLANG_ENABLE_MIMALLOC=${MIKOTO_SLANG_MIMALLOC}
    -DSLANG_EMBED_CORE_MODULE=ON
    -DSLANG_SLANG_LLVM_FLAVOR=DISABLE -DSLANG_EXCLUDE_TINT=ON -DSLANG_EXCLUDE_DAWN=ON
    -DSLANG_EMBED_CORE_MODULE_SOURCE=OFF -DSLANG_ENABLE_PCH=OFF
    -DSLANG_USE_SYSTEM_VULKAN_HEADERS=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
vcpkg_cmake_install()
vcpkg_copy_tools(TOOL_NAMES slang AUTO_CLEAN)
if(VCPKG_TARGET_IS_WINDOWS)
    vcpkg_cmake_config_fixup(PACKAGE_NAME slang CONFIG_PATH cmake)
else()
    vcpkg_cmake_config_fixup(PACKAGE_NAME slang CONFIG_PATH lib/cmake/slang)
endif()
vcpkg_cmake_config_fixup(PACKAGE_NAME mikoto-slang-glslang CONFIG_PATH share/mikoto-slang-glslang)
vcpkg_fixup_pkgconfig()
vcpkg_copy_pdbs()
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share"
    "${CURRENT_PACKAGES_DIR}/share/doc")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE" "${SOURCE_PATH}/external/mimalloc/LICENSE")
file(INSTALL "${SOURCE_PATH}/LICENSES/" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}/LICENSES")
