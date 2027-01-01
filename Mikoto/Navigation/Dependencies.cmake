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

# Recast makes the surfaces, Detour finds ways on them, and its crowd keeps those who walk apart.
# https://github.com/recastnavigation/recastnavigation
if(MIKOTO_USE_VCPKG)
    find_package(recastnavigation CONFIG REQUIRED)

    set_property(TARGET Mikoto PROPERTY MIKOTO_RECAST_LICENSE
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/recastnavigation/copyright")
else()
    block()
        set(BUILD_SHARED_LIBS OFF)
        set(RECASTNAVIGATION_DEMO OFF)
        set(RECASTNAVIGATION_TESTS OFF)
        set(RECASTNAVIGATION_EXAMPLES OFF)

        FetchContent_Declare(recastnavigation
            GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
            GIT_TAG v1.6.0
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL
        )
        FetchContent_MakeAvailable(recastnavigation)

        set_property(TARGET Mikoto PROPERTY MIKOTO_RECAST_LICENSE "${recastnavigation_SOURCE_DIR}/License.txt")
    endblock()
endif()

target_link_libraries(Mikoto PRIVATE
    RecastNavigation::Recast RecastNavigation::Detour RecastNavigation::DetourCrowd)
