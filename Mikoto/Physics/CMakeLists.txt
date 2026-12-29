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

# Engine-neutral physics: the system, the scene bridge, the interfaces and what breaks. These never see an SDK.
file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc Destruction/Sources/*.cc)

target_sources(Mikoto PRIVATE ${SOURCE_FILES})

# A backend's sources are the only ones that see its SDK. Dependencies.cmake
# links each SDK as link-only; its usage requirements ( include directories, definitions,
# options, including transitive ones ) are applied here to that backend's sources alone, so
# an SDK type in any other file fails to compile instead of quietly leaking.
# https://cmake.org/cmake/help/latest/manual/cmake-generator-expressions.7.html#genex:TARGET_PROPERTY
function(mikoto_add_physics_backend directory sdk_target)
    file(GLOB backend_sources CONFIGURE_DEPENDS "${directory}/Sources/*.cc")
    target_sources(Mikoto PRIVATE ${backend_sources})

    # A disabled backend still compiles: its sources are guarded by MIKOTO_ENABLE_*.
    if(NOT sdk_target)
        return()
    endif()

    foreach(requirement IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
        set_property(SOURCE ${backend_sources} TARGET_DIRECTORY Mikoto APPEND PROPERTY
            ${requirement} "$<TARGET_PROPERTY:${sdk_target},INTERFACE_${requirement}>")
    endforeach()

    if(ARGN)
        set_property(SOURCE ${backend_sources} TARGET_DIRECTORY Mikoto APPEND PROPERTY
            COMPILE_DEFINITIONS ${ARGN})
    endif()
endfunction()

mikoto_add_physics_backend(Jolt "${MIKOTO_PHYSICS_JOLT_TARGET}")
mikoto_add_physics_backend(PhysX "${MIKOTO_PHYSICS_PHYSX_TARGET}" PX_PHYSX_STATIC_LIB)
mikoto_add_physics_backend(Box3D "${MIKOTO_PHYSICS_BOX3D_TARGET}")
mikoto_add_physics_backend(Box2D "${MIKOTO_PHYSICS_BOX2D_TARGET}")

# The Jolt backend instantiates many Jolt templates, and the bridge reconciles every component: in a Debug build
# more sections than a normal object file can number.
if(MSVC)
    file(GLOB LARGE_PHYSICS_SOURCES CONFIGURE_DEPENDS Jolt/Sources/*.cc Sources/PhysicsSceneBridge*.cc)
    set_property(SOURCE ${LARGE_PHYSICS_SOURCES} TARGET_DIRECTORY Mikoto
        APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
