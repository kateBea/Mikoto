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

# The player for Android phones and tablets, built on a computer with the preset android-release. Games are made from it
# by the editor, which needs none of this ( BUILDING.md ). Include before the first project().
include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Download.cmake")

set(MIKOTO_ANDROID_NDK "" CACHE PATH "Folder of the Android NDK; empty looks for the newest one")
set(MIKOTO_ANDROID_SDK "" CACHE PATH "Folder of the Android SDK; empty looks where Android Studio puts it")
set(MIKOTO_HOST_BUILD "" CACHE PATH "Build folder of Mikoto for this computer, whose tools are used; empty takes the newest one in build/")

# The engine needs the C++ library of LLVM 21, which is in the NDK r29.
set(MIKOTO_ANDROID_LEAST_NDK 29)
set(MIKOTO_ANDROID_API 28)

# The Java part of SDL has to come from the release whose library is used.
set(MIKOTO_ANDROID_SDL_VERSION 3.4.18)
set(MIKOTO_ANDROID_SDL_CHECKSUM e09e4d6593335d089ba124375e8b8abd0fd75173dffcd2c17012b45af121d4e9)

# A phone plays games and makes none, and these are for computers.
set(MIKOTO_BUILD_EDITOR OFF)
set(MIKOTO_ENABLE_NRD OFF)
set(MIKOTO_ENABLE_OIDN OFF)
set(MIKOTO_ENABLE_ISPC OFF)
set(MIKOTO_ENABLE_DLSS OFF)
set(MIKOTO_ENABLE_PHYSX OFF)
set(MIKOTO_ENABLE_OPENVDB OFF)
set(MIKOTO_ENABLE_TRACY_PROFILING OFF)
set(MIKOTO_ENABLE_DOTNET_SCRIPTING OFF)
set(MKT_BUILD_SLANG OFF)

# The newest of the folders in one, by name.
function(mikoto_find_newest folder result)
    file(GLOB found LIST_DIRECTORIES TRUE "${folder}/*")
    list(SORT found COMPARE NATURAL ORDER DESCENDING)
    set(newest "")

    if(found)
        list(GET found 0 newest)
    endif()

    set(${result} "${newest}" PARENT_SCOPE)
endfunction()

if(NOT MIKOTO_ANDROID_SDK)
    foreach(folder IN ITEMS "$ENV{ANDROID_HOME}" "$ENV{ANDROID_SDK_ROOT}" "$ENV{LOCALAPPDATA}/Android/Sdk" "$ENV{HOME}/Android/Sdk")
        if(folder AND IS_DIRECTORY "${folder}")
            file(TO_CMAKE_PATH "${folder}" folder)
            set(MIKOTO_ANDROID_SDK "${folder}" CACHE PATH "Folder of the Android SDK" FORCE)
            break()
        endif()
    endforeach()
endif()

if(NOT MIKOTO_ANDROID_NDK)
    mikoto_find_newest("${MIKOTO_ANDROID_SDK}/ndk" mikoto_android_ndk)

    if(NOT mikoto_android_ndk)
        file(TO_CMAKE_PATH "$ENV{ANDROID_NDK_HOME}" mikoto_android_ndk)
    endif()

    set(MIKOTO_ANDROID_NDK "${mikoto_android_ndk}" CACHE PATH "Folder of the Android NDK" FORCE)
endif()

set(mikoto_ndk_toolchain "${MIKOTO_ANDROID_NDK}/build/cmake/android.toolchain.cmake")
if(NOT EXISTS "${mikoto_ndk_toolchain}")
    message(FATAL_ERROR
        "The player for phones is built with the Android NDK, and there is none. Android Studio installs it: More Actions > SDK "
        "Manager > SDK Tools, NDK (Side by side) and Android SDK Build-Tools. Or say where it is with MIKOTO_ANDROID_NDK.")
endif()

file(STRINGS "${MIKOTO_ANDROID_NDK}/source.properties" mikoto_ndk_version REGEX "^Pkg.Revision")
string(REGEX REPLACE "^[^=]*= *" "" mikoto_ndk_version "${mikoto_ndk_version}")
if(mikoto_ndk_version VERSION_LESS MIKOTO_ANDROID_LEAST_NDK)
    message(FATAL_ERROR "The NDK in ${MIKOTO_ANDROID_NDK} is ${mikoto_ndk_version}, and Mikoto needs ${MIKOTO_ANDROID_LEAST_NDK} or newer.")
endif()

# vcpkg compiles the libraries with the same one.
set(ENV{ANDROID_NDK_HOME} "${MIKOTO_ANDROID_NDK}")
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${mikoto_ndk_toolchain}" CACHE FILEPATH "The NDK's toolchain" FORCE)
set(ANDROID_ABI arm64-v8a CACHE STRING "Processors of phones" FORCE)
set(ANDROID_PLATFORM "android-${MIKOTO_ANDROID_API}" CACHE STRING "The oldest Android" FORCE)
set(ANDROID_STL c++_static CACHE STRING "The C++ library" FORCE)
message(STATUS "Android: NDK ${mikoto_ndk_version} in ${MIKOTO_ANDROID_NDK}")

# A program that runs while the engine is built, and so on this computer. A build of Mikoto for it has the program.
function(mikoto_import_host_tool target folder)
    if(CMAKE_HOST_WIN32)
        set(file "${target}.exe")
    else()
        set(file "${target}")
    endif()

    if(MIKOTO_HOST_BUILD)
        set(found "${MIKOTO_HOST_BUILD}/${folder}/${file}")
    else()
        file(GLOB found "${CMAKE_SOURCE_DIR}/build/*/${folder}/${file}")
    endif()

    set(newest "")
    set(newest_time 0)

    foreach(program IN LISTS found)
        if(EXISTS "${program}")
            file(TIMESTAMP "${program}" time "%s" UTC)

            if(time GREATER newest_time)
                set(newest "${program}")
                set(newest_time "${time}")
            endif()
        endif()
    endforeach()

    if(NOT newest)
        message(FATAL_ERROR
            "${target} runs on this computer while the player for phones is built. Build Mikoto for this computer first, or say with "
            "MIKOTO_HOST_BUILD where such a build is.")
    endif()

    message(STATUS "Android: ${newest}")
    add_executable(${target} IMPORTED GLOBAL)
    set_target_properties(${target} PROPERTIES IMPORTED_LOCATION "${newest}")
endfunction()

# Java, which Android Studio has as well.
function(mikoto_find_java result)
    find_program(MIKOTO_JAVA java NO_CMAKE_FIND_ROOT_PATH
        HINTS
            "$ENV{JAVA_HOME}/bin"
            "$ENV{ProgramFiles}/Android/Android Studio/jbr/bin"
            "$ENV{LOCALAPPDATA}/Programs/Android Studio/jbr/bin"
            /opt/android-studio/jbr/bin
            /snap/android-studio/current/jbr/bin
        DOC "Java, which translates SDL's classes for Android")

    if(NOT MIKOTO_JAVA)
        message(FATAL_ERROR "SDL's classes are translated for Android with Java, and there is none. Set MIKOTO_JAVA to the one of Android Studio: jbr/bin/java in its folder.")
    endif()

    set(${result} "${MIKOTO_JAVA}" PARENT_SCOPE)
endfunction()

# What is beside the library of the player: SDL's classes, which Android starts, as classes.dex, and the other libraries.
function(mikoto_deploy_android target)
    set(folder "${CMAKE_BINARY_DIR}/_deps/mikoto_android_sdl")
    set(release "SDL3-devel-${MIKOTO_ANDROID_SDL_VERSION}-android")
    set(classes "${folder}/classes.jar")
    mikoto_download("https://github.com/libsdl-org/SDL/releases/download/release-${MIKOTO_ANDROID_SDL_VERSION}/${release}.zip"
        "${folder}/${release}.zip" ${MIKOTO_ANDROID_SDL_CHECKSUM})
    file(ARCHIVE_EXTRACT INPUT "${folder}/${release}.zip" DESTINATION "${folder}" PATTERNS "*.aar")
    file(ARCHIVE_EXTRACT INPUT "${folder}/SDL3-${MIKOTO_ANDROID_SDL_VERSION}.aar" DESTINATION "${folder}" PATTERNS classes.jar)

    mikoto_find_newest("${MIKOTO_ANDROID_SDK}/build-tools" build_tools)
    mikoto_find_newest("${MIKOTO_ANDROID_SDK}/platforms" platform)

    if(NOT EXISTS "${build_tools}/lib/d8.jar" OR NOT EXISTS "${platform}/android.jar")
        message(FATAL_ERROR
            "SDL's classes are translated with the build tools of Android, and they aren't in \"${MIKOTO_ANDROID_SDK}\". Android Studio "
            "installs them: More Actions > SDK Manager, a platform and, in SDK Tools, Android SDK Build-Tools. Or say where the SDK is with "
            "MIKOTO_ANDROID_SDK.")
    endif()

    mikoto_find_java(java)
    set(dex "${folder}/classes.dex")
    add_custom_command(
        OUTPUT "${dex}"
        COMMAND "${java}" -cp "${build_tools}/lib/d8.jar" com.android.tools.r8.D8 --release --min-api ${MIKOTO_ANDROID_API}
            --lib "${platform}/android.jar" --output "${folder}" "${classes}"
        DEPENDS "${classes}"
        COMMENT "Translating SDL's classes for Android"
        VERBATIM)
    add_custom_target(${target}Classes DEPENDS "${dex}")
    add_dependencies(${target} ${target}Classes)

    # The whole library is for reading crash reports, and ten times as large.
    set(output "$<TARGET_FILE_DIR:${target}>")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${output}/Symbols"
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${target}>" "${output}/Symbols"
        COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:${target}>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SDL3::SDL3-shared>" "${dex}" "${output}"
        VERBATIM)
endfunction()
