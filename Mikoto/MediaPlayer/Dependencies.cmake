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

target_include_directories(Mikoto PUBLIC "${MIKOTO_SOURCE_DIR}/Vendor/h264")

# fdk-aac decodes the AAC soundtrack of a video on every platform. vcpkg's default build is
# the AAC-LC decoder without SBR/PS ( HE-AAC ); HE-AAC tracks fail with a clear error.
# https://github.com/mstorsjo/fdk-aac
if(MIKOTO_USE_VCPKG)
    find_package(fdk-aac CONFIG REQUIRED)
    target_link_libraries(Mikoto PRIVATE FDK-AAC::fdk-aac)
else()
    set(BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(fdk-aac
        GIT_REPOSITORY https://github.com/mstorsjo/fdk-aac.git
        GIT_TAG v2.0.3
    )
    FetchContent_MakeAvailable(fdk-aac)
    target_link_libraries(Mikoto PRIVATE FDK-AAC::fdk-aac)
endif()