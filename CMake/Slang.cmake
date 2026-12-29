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

include_guard(GLOBAL)

# The release in Vendor/Slang, which is also the one that gets built ( Ports/shader-slang ).
set(MIKOTO_SLANG_VERSION 2026.24.2)

# Whether Slang is built with the engine is up to the application: it sets MKT_BUILD_SLANG before project(), where vcpkg
# reads it ( Mikoto-Editor/EngineOptions.cmake ). Without it, the binaries in Vendor/Slang are used, and where there are
# none for the platform, it is built after all.
set(MIKOTO_SLANG_ROOT "" CACHE PATH "Folder of the shipped Slang binaries (empty uses the one in Mikoto/Vendor/Slang for this platform)")

# The compiler, and what it loads to optimize SPIR-V. The rest of a Slang release is for other targets than ours.
if(CMAKE_HOST_WIN32)
    set(MIKOTO_SLANG_LIBRARY bin/slang-compiler.dll)
    set(MIKOTO_SLANG_PLUGIN bin/slang-glslang.dll)
    set(MIKOTO_SLANG_IMPORT_LIBRARY lib/slang-compiler.lib)
else()
    # Their own names, not the links to them: git on Windows checks links out as text.
    set(MIKOTO_SLANG_LIBRARY "lib/libslang-compiler.so.0.${MIKOTO_SLANG_VERSION}")
    set(MIKOTO_SLANG_PLUGIN "lib/libslang-glslang-${MIKOTO_SLANG_VERSION}.so")
    set(MIKOTO_SLANG_IMPORT_LIBRARY "")
endif()

# The folder with the binaries for this platform, empty when we ship none. It runs before project(), which is why it asks
# for the machine that builds.
function(mikoto_find_shipped_slang result)
    cmake_host_system_information(RESULT architecture QUERY OS_PLATFORM)
    string(TOLOWER "${architecture}" architecture)

    if(NOT architecture MATCHES "^(amd64|x86_64|x64)$")
        set(platform "")
    elseif(CMAKE_HOST_WIN32)
        set(platform windows-x86_64)
    elseif(CMAKE_HOST_UNIX AND NOT CMAKE_HOST_APPLE)
        set(platform linux-x86_64-glibc-2.28)
    endif()

    set(folder "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../Mikoto/Vendor/Slang/slang-${MIKOTO_SLANG_VERSION}-${platform}")
    cmake_path(NORMAL_PATH folder)

    if(platform AND EXISTS "${folder}/${MIKOTO_SLANG_LIBRARY}")
        set(${result} "${folder}" PARENT_SCOPE)
    else()
        set(${result} "" PARENT_SCOPE)
    endif()
endfunction()

if(NOT MKT_BUILD_SLANG)
    if(MIKOTO_SLANG_ROOT)
        get_filename_component(MIKOTO_SHIPPED_SLANG "${MIKOTO_SLANG_ROOT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/../Mikoto")
    else()
        mikoto_find_shipped_slang(MIKOTO_SHIPPED_SLANG)
    endif()

    if(NOT MIKOTO_SHIPPED_SLANG)
        message(STATUS "Slang: no binaries for this platform, so it is built with the engine")
        set(MKT_BUILD_SLANG ON)
    endif()
endif()

function(mikoto_import_shipped_slang)
    foreach(slang_file IN ITEMS include/slang.h "${MIKOTO_SLANG_LIBRARY}" "${MIKOTO_SLANG_PLUGIN}" ${MIKOTO_SLANG_IMPORT_LIBRARY})
        if(NOT EXISTS "${MIKOTO_SHIPPED_SLANG}/${slang_file}")
            message(FATAL_ERROR
                "Slang's binaries are incomplete: ${MIKOTO_SHIPPED_SLANG}/${slang_file} is missing. Unpack Slang "
                "${MIKOTO_SLANG_VERSION} there, set MIKOTO_SLANG_ROOT to where it is, or set MKT_BUILD_SLANG=ON to build it.")
        endif()
    endforeach()

    # The same two targets that a build of Slang has.
    add_library(slang SHARED IMPORTED GLOBAL)
    set_target_properties(slang PROPERTIES
        IMPORTED_LOCATION "${MIKOTO_SHIPPED_SLANG}/${MIKOTO_SLANG_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${MIKOTO_SHIPPED_SLANG}/include")
    if(MIKOTO_SLANG_IMPORT_LIBRARY)
        set_target_properties(slang PROPERTIES IMPORTED_IMPLIB "${MIKOTO_SHIPPED_SLANG}/${MIKOTO_SLANG_IMPORT_LIBRARY}")
    endif()
    add_library(mikoto-slang-glslang MODULE IMPORTED GLOBAL)
    set_target_properties(mikoto-slang-glslang PROPERTIES IMPORTED_LOCATION "${MIKOTO_SHIPPED_SLANG}/${MIKOTO_SLANG_PLUGIN}")

    message(STATUS "Slang: the binaries in ${MIKOTO_SHIPPED_SLANG}")
endfunction()
