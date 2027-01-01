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

include("${CMAKE_CURRENT_LIST_DIR}/Download.cmake")

# What compresses textures ( Assets/TextureEncoder.hh ), each as the few files it needs:
#   bcdec        reads every block format
#   rgbcx        BC4 and BC5
#   bc7e_scalar  BC7 in plain C++
#   Intel's ISPC texture compressor  BC7 and BC6H, much faster; needs the ISPC compiler
#   Arm's astcenc  ASTC, for games on phones
function(mikoto_add_texture_encoders)
    set(directory "${FETCHCONTENT_BASE_DIR}/mikoto_texture_encoders")
    if(NOT FETCHCONTENT_BASE_DIR)
        set(directory "${CMAKE_BINARY_DIR}/_deps/mikoto_texture_encoders")
    endif()

    set(github "https://raw.githubusercontent.com")
    set(bcdec "${github}/iOrange/bcdec/80859ed3b7afb1c527a2a99d70c61457bea72d0c")
    set(rgbcx "${github}/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0")
    set(basis "${github}/BinomialLLC/basis_universal/c9891ef68870d5e9e46b4ba73a9d7be960e2a019/encoder")
    set(intel "${github}/GameTechDev/ISPCTextureCompressor/79ddbc90334fc31edd438e68ccb0fe99b4e15aab/ispc_texcomp")

    mikoto_download("${bcdec}/bcdec.h" "${directory}/bcdec.h" 134520764d96f70a27db814173616c89ad85db95fbd3328417c7a8c77e7ca189)
    mikoto_download("${rgbcx}/rgbcx.cpp" "${directory}/rgbcx.cpp" 059243ce8e8e3ec634bc1e3da3996115aaf36196a8d75a24d3dbb3c8bfe0ca98)
    mikoto_download("${rgbcx}/rgbcx.h" "${directory}/rgbcx.h" 111bd4c0211eca172bec9d757e2e597a47c4e4731bb122c9e8761dca85711bba)
    mikoto_download("${rgbcx}/rgbcx_table4.h" "${directory}/rgbcx_table4.h" 5051cf4ce17cb1f9d011ef788b7c8d174f2270532da0514c9f394830bab72f36)
    mikoto_download("${basis}/basisu_bc7e_scalar.cpp" "${directory}/basisu_bc7e_scalar.cpp" 684b106e6037042bee065694e5956a97ba91cf2b2417c1a44217e0087a5e808f)
    mikoto_download("${basis}/basisu_bc7e_scalar.h" "${directory}/basisu_bc7e_scalar.h" 5395f673cbdb9b4ce5115d18369f36b6002712bf88ac3ce71170cdeace889b79)

    add_library(mikoto_texture_encoders STATIC
        "${directory}/rgbcx.cpp"
        "${directory}/basisu_bc7e_scalar.cpp")
    target_include_directories(mikoto_texture_encoders SYSTEM PUBLIC "${directory}")
    target_compile_features(mikoto_texture_encoders PUBLIC cxx_std_20)
    set_target_properties(mikoto_texture_encoders PROPERTIES
        FOLDER "Dependencies"
        POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(mikoto_texture_encoders PRIVATE /W0)
    else()
        target_compile_options(mikoto_texture_encoders PRIVATE -w)
    endif()

    if(MIKOTO_ENABLE_ISPC)
        mikoto_download("${intel}/kernel.ispc" "${directory}/kernel.ispc" 9562c59daf23621917ce91f6fb2f100343f3fc64ea4036202f3c5258ece4f479)
        mikoto_download("${intel}/ispc_texcomp.cpp" "${directory}/ispc_texcomp.cpp" dc79ef177d66f01034905019d296915ceaa5021b5d776ce668979523d92d79fe)
        mikoto_download("${intel}/ispc_texcomp.h" "${directory}/ispc_texcomp.h" 6cc6541b086aad4848b581da6deff7acad7e749fec4d3985759d3dbcb98018b9)
        mikoto_find_ispc("${directory}" ispc)

        # One object per instruction set and one that picks the best at run time.
        set(objects "${directory}/kernel_ispc${CMAKE_CXX_OUTPUT_EXTENSION}")
        foreach(set IN ITEMS sse4 avx2 avx512skx)
            list(APPEND objects "${directory}/kernel_ispc_${set}${CMAKE_CXX_OUTPUT_EXTENSION}")
        endforeach()

        set(flags --target=sse4-i32x4,avx2-i32x8,avx512skx-x16 --arch=x86-64 -O2 --opt=fast-math --woff)
        if(NOT WIN32)
            list(APPEND flags --pic)
        endif()

        add_custom_command(
            OUTPUT ${objects} "${directory}/kernel_ispc.h"
            COMMAND "${ispc}" "${directory}/kernel.ispc" -o "${directory}/kernel_ispc${CMAKE_CXX_OUTPUT_EXTENSION}"
                -h "${directory}/kernel_ispc.h" ${flags}
            DEPENDS "${directory}/kernel.ispc"
            COMMENT "Compiling the texture encoder with ISPC"
            VERBATIM)
        target_sources(mikoto_texture_encoders PRIVATE
            "${directory}/ispc_texcomp.cpp" "${directory}/kernel_ispc.h" ${objects})
        set_source_files_properties(${objects} PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
        target_compile_definitions(mikoto_texture_encoders PUBLIC MIKOTO_ENABLE_ISPC=1)
    else()
        target_compile_definitions(mikoto_texture_encoders PUBLIC MIKOTO_ENABLE_ISPC=0)
    endif()

    mikoto_add_phone_encoder()
endfunction()

# Arm's encoder, without its program: only the sources of the library. Phones play games and make none, so it isn't
# built for them.
function(mikoto_add_phone_encoder)
    if(ANDROID)
        target_compile_definitions(mikoto_texture_encoders PUBLIC MIKOTO_ENABLE_ASTC=0)
        return()
    endif()

    include(FetchContent)
    FetchContent_Declare(mikoto_astcenc
        URL https://codeload.github.com/ARM-software/astc-encoder/zip/0affb51aaf0e0de3a8b038fa32487d59754a1eed # 5.7.1
        URL_HASH SHA256=f19748b78848ad7e923a633a2b6cf7900887e7e29ffc7745c5747a6287f05168
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        # A folder without a CMakeLists.txt: only the files below are built.
        SOURCE_SUBDIR Docs)
    FetchContent_MakeAvailable(mikoto_astcenc)

    file(GLOB sources "${mikoto_astcenc_SOURCE_DIR}/Source/astcenc_*.cpp")
    target_sources(mikoto_texture_encoders PRIVATE ${sources})
    target_include_directories(mikoto_texture_encoders SYSTEM PUBLIC "${mikoto_astcenc_SOURCE_DIR}/Source")
    target_compile_definitions(mikoto_texture_encoders PUBLIC MIKOTO_ENABLE_ASTC=1)

    # What every x86-64 processor has.
    set_source_files_properties(${sources} PROPERTIES COMPILE_DEFINITIONS
        "ASTCENC_NEON=0;ASTCENC_SVE=0;ASTCENC_SSE=20;ASTCENC_AVX=0;ASTCENC_POPCNT=0;ASTCENC_F16C=0;ASTCENC_X86_GATHERS=0")
endfunction()

# The ISPC compiler: one on the machine, or the release, unpacked beside the encoders.
function(mikoto_find_ispc directory result)
    find_program(MIKOTO_ISPC_COMPILER ispc DOC "ISPC compiler (downloaded when there is none)")
    if(MIKOTO_ISPC_COMPILER)
        set(${result} "${MIKOTO_ISPC_COMPILER}" PARENT_SCOPE)
        return()
    endif()

    set(release "https://github.com/ispc/ispc/releases/download/v1.24.0")
    if(CMAKE_HOST_WIN32)
        set(name "ispc-v1.24.0-windows")
        set(archive "${name}.zip")
        set(checksum a7c21cb2434f5364acbdf0933af6de49198458ed6f0b62012e03c3325c972649)
        set(program "${directory}/${name}/bin/ispc.exe")
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        set(name "ispc-v1.24.0-linux")
        set(archive "${name}.tar.gz")
        set(checksum b3e5f71fd93aeaec7634179274b52572e59e700b8ff48c13d0f46708ee61a2c5)
        set(program "${directory}/${name}/bin/ispc")
    else()
        message(FATAL_ERROR "No ISPC release is known for ${CMAKE_HOST_SYSTEM_NAME}. Set MIKOTO_ISPC_COMPILER, or turn MIKOTO_ENABLE_ISPC off.")
    endif()

    if(NOT EXISTS "${program}")
        mikoto_download("${release}/${archive}" "${directory}/${archive}" ${checksum})
        file(ARCHIVE_EXTRACT INPUT "${directory}/${archive}" DESTINATION "${directory}" PATTERNS "${name}/bin/*")
        file(REMOVE "${directory}/${archive}")
    endif()

    set(${result} "${program}" PARENT_SCOPE)
endfunction()
