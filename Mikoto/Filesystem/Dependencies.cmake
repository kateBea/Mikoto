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

if(MIKOTO_USE_VCPKG)
    find_package(zstd CONFIG REQUIRED)
    find_package(ZLIB REQUIRED)
    target_link_libraries(Mikoto PRIVATE zstd::libzstd_static)

    # Also for the packages of phones ( Mikoto-Runtime ).
    target_link_libraries(Mikoto PUBLIC ZLIB::ZLIB)

    target_include_directories(Mikoto PUBLIC "${MIKOTO_SOURCE_DIR}/Vendor/Filewatch")

    # Dialogs of computers ( FileDialogs.cc ).
    if(NOT ANDROID)
        find_package(nfd CONFIG REQUIRED)
        find_path(MIKOTO_PFD_INCLUDE_DIR portable-file-dialogs.h REQUIRED)

        target_link_libraries(Mikoto PUBLIC nfd::nfd)
        target_include_directories(Mikoto PUBLIC "${MIKOTO_PFD_INCLUDE_DIR}")
    endif()
else()
    # File storage owns the codec, independently of optional cloud/texture dependencies.
    if(NOT TARGET libzstd_static)
        set(ZSTD_BUILD_STATIC ON)
        set(ZSTD_BUILD_SHARED OFF)
        set(ZSTD_BUILD_PROGRAMS OFF)
        set(ZSTD_BUILD_TESTS OFF)
        set(ZSTD_BUILD_CONTRIB OFF)
        set(ZSTD_MULTITHREAD_SUPPORT OFF)
        set(ZSTD_USE_STATIC_RUNTIME ON)

        FetchContent_Declare(mikoto_file_zstd
            GIT_REPOSITORY https://github.com/facebook/zstd.git
            GIT_TAG v1.5.7
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR build/cmake
        )
        FetchContent_MakeAvailable(mikoto_file_zstd)
    endif()
    target_link_libraries(Mikoto PRIVATE libzstd_static)

    # Archives of exported games.
    find_package(ZLIB QUIET)

    if(NOT TARGET ZLIB::ZLIB)
        set(ZLIB_BUILD_EXAMPLES OFF)

        FetchContent_Declare(mikoto_zlib
            GIT_REPOSITORY https://github.com/madler/zlib.git
            GIT_TAG v1.3.1
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL
        )
        FetchContent_MakeAvailable(mikoto_zlib)
        target_include_directories(zlibstatic INTERFACE "${mikoto_zlib_SOURCE_DIR}" "${mikoto_zlib_BINARY_DIR}")
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
    endif()

    target_link_libraries(Mikoto PUBLIC ZLIB::ZLIB)

    # nativefiledialog-extended
    FetchContent_Declare(nfd
        GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
        GIT_TAG v1.4.1
    )
    FetchContent_MakeAvailable(nfd)

    # PFD
    FetchContent_Declare(
        pfd
        GIT_REPOSITORY https://github.com/samhocevar/portable-file-dialogs.git
        GIT_TAG 0.1.0
    )
    FetchContent_MakeAvailable(pfd)

    # Filewatch
    # Using https://github.com/ThomasMonkman/filewatch/tree/feature/fix-filesystem (currently working branch)
    # It is single header
    set(FILEWATCH_ROOT "${MIKOTO_SOURCE_DIR}/Vendor/Filewatch")
    set(FILEWATCH_INCLUDE_DIR "${FILEWATCH_ROOT}")

    target_link_libraries(Mikoto PUBLIC nfd portable_file_dialogs)
    target_include_directories(Mikoto PUBLIC "${FILEWATCH_INCLUDE_DIR}")
endif()
