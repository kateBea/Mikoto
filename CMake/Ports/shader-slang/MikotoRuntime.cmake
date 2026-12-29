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

# Upstream installs this optional module even when no compiler depends on it. Include it in the package build so
# install(EXPORT) stays valid.
set_property(TARGET slang-glsl-module PROPERTY EXCLUDE_FROM_ALL FALSE)

# What optimizes and checks SPIR-V, compiled from the same source revision as the compiler that loads it.
find_package(glslang CONFIG REQUIRED)
find_package(SPIRV-Tools CONFIG REQUIRED)
find_package(SPIRV-Tools-opt CONFIG REQUIRED)
find_package(SPIRV-Tools-link CONFIG REQUIRED)
# Slang uses glslang's source-tree include spelling (SPIRV/...), whereas the
# installed package nests those headers under include/glslang.
find_path(MIKOTO_GLSLANG_SOURCE_INCLUDE_DIR SPIRV/GlslangToSpv.h
    PATH_SUFFIXES glslang REQUIRED)
add_library(mikoto-slang-glslang MODULE "${CMAKE_CURRENT_SOURCE_DIR}/source/slang-glslang/slang-glslang.cpp")
target_compile_features(mikoto-slang-glslang PRIVATE cxx_std_20)
target_include_directories(mikoto-slang-glslang PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/source" "${MIKOTO_GLSLANG_SOURCE_INCLUDE_DIR}")
target_link_libraries(mikoto-slang-glslang PRIVATE
    glslang::glslang glslang::SPIRV SPIRV-Tools-opt SPIRV-Tools-link)
if(SLANG_ENABLE_MIMALLOC)
    # SPIRV-Tools comes without mimalloc from its own package: this gives it to the whole DLL.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/mikoto-slang-glslang-allocator.cpp" "#include <mimalloc-new-delete.h>\n")
    target_sources(mikoto-slang-glslang PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mikoto-slang-glslang-allocator.cpp")
    target_compile_definitions(mikoto-slang-glslang PRIVATE SLANG_GLSLANG_USES_MIMALLOC=1)
    target_link_libraries(mikoto-slang-glslang PRIVATE mimalloc-static)
    # Without the real language version, mimalloc leaves out aligned new and delete.
    target_compile_options(mikoto-slang-glslang PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>")
endif()
set_target_properties(mikoto-slang-glslang PROPERTIES
    EXPORT_NAME slang-glslang DEBUG_POSTFIX ""
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    set_target_properties(mikoto-slang-glslang PROPERTIES OUTPUT_NAME slang-glslang)
    set(mikoto_runtime_dir bin)
else()
    set_target_properties(mikoto-slang-glslang PROPERTIES OUTPUT_NAME "slang-glslang-${SLANG_VERSION_NUMERIC}")
    set(mikoto_runtime_dir lib)
endif()
install(TARGETS mikoto-slang-glslang EXPORT MikotoSlangRuntime
    LIBRARY DESTINATION ${mikoto_runtime_dir} RUNTIME DESTINATION bin)
install(EXPORT MikotoSlangRuntime FILE mikoto-slang-glslang-config.cmake
    NAMESPACE mikoto:: DESTINATION share/mikoto-slang-glslang)
