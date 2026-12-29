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

# Each SDK is linked link-only: Physics/CMakeLists.txt gives its usage requirements to that
# backend's sources and nothing else. MIKOTO_PHYSICS_<BACKEND>_TARGET names the
# SDK target for it; empty when the backend is disabled.
# https://cmake.org/cmake/help/latest/manual/cmake-generator-expressions.7.html#genex:LINK_ONLY
set(MIKOTO_PHYSICS_PHYSX_TARGET "")
set(MIKOTO_PHYSICS_BOX3D_TARGET "")
set(MIKOTO_PHYSICS_BOX2D_TARGET "")

if(MIKOTO_USE_VCPKG)
    find_package(Jolt CONFIG REQUIRED)

    set(MIKOTO_PHYSICS_JOLT_TARGET Jolt::Jolt)
else()
    # JoltPhysics
    # Mikoto uses exceptions. Jolt otherwise exports
    # _HAS_EXCEPTIONS=0 to its consumers on MSVC, changing std::exception's
    # implementation across library boundaries and corrupting error handling.
    # FORCE also repairs existing build directories configured with Jolt's default.
    set(JPH_DEBUG_RENDERER ON CACHE BOOL "Debug renderer is always enabled" FORCE)
    set(CPP_RTTI_ENABLED ON CACHE BOOL "Build Jolt with RTTI" FORCE)
    set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "Enable exceptions consistently with Mikoto" FORCE)
    # Large worlds: positions in double, as in the vcpkg overlay port.
    set(DOUBLE_PRECISION ON CACHE BOOL "Build Jolt with double-precision positions" FORCE)
    # No Jolt compute in Mikoto, so no shader compiler needed ( as in the vcpkg overlay port ).
    set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
    set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
    set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        # v5.7.0: works around MSVC 14.52's /fp:fast miscompiling quaternion math in 5.6.0.
        GIT_TAG v5.7.0
        SOURCE_SUBDIR Build
    )
    FetchContent_MakeAvailable(JoltPhysics)

    # The vcpkg port's patch, for sources that don't have it yet.
    find_package(Git REQUIRED)
    set(jolt_patch "${CMAKE_SOURCE_DIR}/CMake/Ports/joltphysics/growing-contacts.patch")
    set(jolt_apply "${GIT_EXECUTABLE}" apply --ignore-whitespace)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${jolt_patch}")
    execute_process(COMMAND ${jolt_apply} --reverse --check "${jolt_patch}"
        WORKING_DIRECTORY "${joltphysics_SOURCE_DIR}"
        RESULT_VARIABLE jolt_is_unpatched OUTPUT_QUIET ERROR_QUIET)
    if(jolt_is_unpatched)
        execute_process(COMMAND ${jolt_apply} "${jolt_patch}"
            WORKING_DIRECTORY "${joltphysics_SOURCE_DIR}"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()

    set(MIKOTO_PHYSICS_JOLT_TARGET Jolt)
    if(MSVC)
        target_compile_options(Jolt PRIVATE /wd4865 /WX- /Zc:enumTypes-)
    endif()
endif()

target_link_libraries(Mikoto PRIVATE "$<LINK_ONLY:${MIKOTO_PHYSICS_JOLT_TARGET}>")

if(MIKOTO_ENABLE_PHYSX)
    # 5.10.0 supplies its own FetchContent entry point. Use it with either
    # dependency provider so the SDK version matches across builds.
    # https://github.com/NVIDIA-Omniverse/PhysX/blob/ovphysx-0.5.11/physx/CMakeLists.txt
    block()
        set(PX_GENERATE_GPU_PROJECTS OFF)
        set(PX_GENERATE_GPU_PROJECTS_ONLY OFF)
        set(PX_GENERATE_GPU_STATIC_LIBRARIES OFF)
        set(PX_GENERATE_STATIC_LIBRARIES ON)

        # Match the SDK's own language standard and Mikoto's MSVC runtime.
        set(CMAKE_CXX_STANDARD 14)
        if(MSVC)
            set(NV_USE_STATIC_WINCRT ON)
        endif()

        # The SDK builds with -Werror and hides GCC's -Wuninitialized, but not this sibling, which GCC 15 reports.
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            string(APPEND CMAKE_CXX_FLAGS " -Wno-maybe-uninitialized")
        endif()

        FetchContent_Declare(PhysX
            GIT_REPOSITORY https://github.com/NVIDIA-Omniverse/PhysX.git
            GIT_TAG ovphysx-0.5.11
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR physx
            EXCLUDE_FROM_ALL
        )
        FetchContent_MakeAvailable(PhysX)

        set_property(TARGET Mikoto PROPERTY MIKOTO_PHYSX_LICENSE "${physx_SOURCE_DIR}/LICENSE.md")
    endblock()

    # Only the PhysX backend sources include SDK headers; PX_PHYSX_STATIC_LIB goes to them alone.
    set(MIKOTO_PHYSICS_PHYSX_TARGET physx_lib)
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_PHYSX=1)
    target_link_libraries(Mikoto PRIVATE "$<LINK_ONLY:physx_lib>")
endif()

if(MIKOTO_ENABLE_BOX2D)
    # Pin the C API independently of the dependency provider. Embed only the
    # static runtime library; samples, tools and upstream Tracy remain disabled.
    # https://github.com/erincatto/box2d/blob/v3.2.0/CMakeLists.txt
    block()
        set(BUILD_SHARED_LIBS OFF)
        set(BOX2D_SAMPLES OFF)
        set(BOX2D_BENCHMARKS OFF)
        set(BOX2D_DOCS OFF)
        set(BOX2D_UNIT_TESTS OFF)
        set(BOX2D_PROFILE OFF)

        FetchContent_Declare(Box2D
            GIT_REPOSITORY https://github.com/erincatto/box2d.git
            GIT_TAG v3.2.0
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL
        )
        FetchContent_MakeAvailable(Box2D)

        set_property(TARGET Mikoto PROPERTY MIKOTO_BOX2D_LICENSE "${box2d_SOURCE_DIR}/LICENSE")
    endblock()

    set(MIKOTO_PHYSICS_BOX2D_TARGET box2d::box2d)
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_BOX2D=1)
    target_link_libraries(Mikoto PRIVATE "$<LINK_ONLY:box2d::box2d>")
endif()

if(MIKOTO_ENABLE_BOX3D)
    # Pin the C API independently of the dependency provider. Embed only the
    # static runtime library; samples, tools and upstream Tracy remain disabled.
    # https://github.com/erincatto/box3d/blob/v0.1.0/CMakeLists.txt
    block()
        set(BUILD_SHARED_LIBS OFF)
        set(BOX3D_SAMPLES OFF)
        set(BOX3D_BENCHMARKS OFF)
        set(BOX3D_DOCS OFF)
        set(BOX3D_UNIT_TESTS OFF)
        set(BOX3D_PROFILE OFF)

        # Large worlds: positions in double, as Jolt's.
        set(BOX3D_DOUBLE_PRECISION ON)

        FetchContent_Declare(Box3D
            GIT_REPOSITORY https://github.com/erincatto/box3d.git
            GIT_TAG v0.1.0
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL
        )
        FetchContent_MakeAvailable(Box3D)

        set_property(TARGET Mikoto PROPERTY MIKOTO_BOX3D_LICENSE "${box3d_SOURCE_DIR}/LICENSE")
    endblock()

    set(MIKOTO_PHYSICS_BOX3D_TARGET box3d::box3d)
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_BOX3D=1)
    target_link_libraries(Mikoto PRIVATE "$<LINK_ONLY:box3d::box3d>")
endif()
