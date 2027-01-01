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

# Shared resources and runtime dependencies for the editor and standalone player.
include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/RTXDI.cmake")

# Keeps a copy of a folder beside an application, as part of its ${target}Resources target: only what
# changed is copied, and what is gone from the source goes from the copy ( DeployResources.cmake ).
# folder is the copy's path beside the application, and manifest the file there that lists it. A last
# argument leaves out the paths that match it, a regular expression.
function(mikoto_deploy_folder target source folder manifest)
    add_custom_command(TARGET ${target}Resources POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DMIKOTO_SOURCE=${source}"
            "-DMIKOTO_DESTINATION=$<TARGET_FILE_DIR:${target}>"
            "-DMIKOTO_FOLDER=${folder}"
            "-DMIKOTO_MANIFEST=$<TARGET_FILE_DIR:${target}>/${manifest}"
            "-DMIKOTO_EXCLUDE=${ARGN}"
            -P "${CMAKE_SOURCE_DIR}/CMake/DeployResources.cmake"
        VERBATIM)
endfunction()

function(mikoto_deploy_application target)
    # The engine's own resources, which every application needs. An application with files of its
    # own adds them to this target ( mikoto_deploy_folder ).
    add_custom_target(${target}Resources COMMENT "Synchronizing ${target} resources...")
    mikoto_deploy_folder(${target} "${CMAKE_SOURCE_DIR}/Mikoto/Resources" Resources MikotoResources.manifest)
    mikoto_deploy_rtxdi(${target})
    add_dependencies(${target} ${target}Resources)

    # Scripts and shaders are compiled on computers alone.
    if(NOT ANDROID)
        # Both applications deploy the native scripting SDK beside their resources: Mikoto/ holds
        # what a project's C++ script module includes ( MikotoScript.hh and the generated API ),
        # bin/ the header tool its build runs ( ScriptBuilder.cc ).
        set(MIKOTO_SDK_DIRECTORY "$<TARGET_FILE_DIR:${target}>/Resources/NativeScriptSDK")
        file(GLOB MIKOTO_SDK_HEADERS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/Mikoto/Scripting/Api/Mikoto*.hh")

        # Spelled out: applications are declared before the engine sets MIKOTO_SCRIPT_API_GENERATED.
        set(MIKOTO_SDK_GENERATED "${CMAKE_BINARY_DIR}/Generated/ScriptApi")
        add_custom_target(${target}NativeScriptSDK
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${MIKOTO_SDK_DIRECTORY}/Mikoto" "${MIKOTO_SDK_DIRECTORY}/bin"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                ${MIKOTO_SDK_HEADERS}
                "${MIKOTO_SDK_GENERATED}/MikotoScriptApi.g.hh"
                "${MIKOTO_SDK_GENERATED}/MikotoScriptAbi.g.hh"
                "${MIKOTO_SDK_DIRECTORY}/Mikoto"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:MikotoHeaderTool>" "${MIKOTO_SDK_DIRECTORY}/bin"
            VERBATIM)
        add_dependencies(${target} ${target}NativeScriptSDK)
        add_dependencies(${target}NativeScriptSDK ${target}Resources MikotoScriptApi MikotoHeaderTool)

        # Slang, and the optimizer that it loads: both from the same release.
        add_dependencies(${target} slang mikoto-slang-glslang)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:slang>" "$<TARGET_FILE:mikoto-slang-glslang>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()

    # DirectX's shader compiler ( DXC.cmake ).
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_DXC_RUNTIME>" "$<TARGET_FILE_DIR:${target}>"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/Licenses/DXC"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_DXC_LICENSES>" "$<TARGET_FILE_DIR:${target}>/Licenses/DXC"
            COMMAND_EXPAND_LISTS
            VERBATIM)
    endif()

    # Steam Audio supplies a shared runtime in both dependency modes.
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:mikoto-steamaudio>" "$<TARGET_FILE_DIR:${target}>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:${target}>/Licenses/SteamAudio"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_PROPERTY:mikoto-steamaudio,MIKOTO_LICENSE_DIR>/THIRDPARTY.md"
            "${CMAKE_SOURCE_DIR}/Mikoto/Audio/SteamAudio-LICENSE.md"
            "$<TARGET_FILE_DIR:${target}>/Licenses/SteamAudio"
        VERBATIM)

    if(MIKOTO_ENABLE_PHYSX)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:${target}>/Licenses/PhysX"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_PHYSX_LICENSE>"
                "$<TARGET_FILE_DIR:${target}>/Licenses/PhysX/LICENSE.md"
            VERBATIM)
    endif()

    if(MIKOTO_MODULE_NAVIGATION)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:${target}>/Licenses/RecastNavigation"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_RECAST_LICENSE>"
                "$<TARGET_FILE_DIR:${target}>/Licenses/RecastNavigation/LICENSE"
            VERBATIM)
    endif()

    if(MIKOTO_ENABLE_BOX2D)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:${target}>/Licenses/Box2D"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_BOX2D_LICENSE>"
                "$<TARGET_FILE_DIR:${target}>/Licenses/Box2D/LICENSE"
            VERBATIM)
    endif()

    if(MIKOTO_ENABLE_BOX3D)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:${target}>/Licenses/Box3D"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_BOX3D_LICENSE>"
                "$<TARGET_FILE_DIR:${target}>/Licenses/Box3D/LICENSE"
            VERBATIM)
    endif()

    if(MIKOTO_ENABLE_DLSS AND WIN32 AND MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
       NOT CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_DLSS_RUNTIME>" "$<TARGET_FILE_DIR:${target}>"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/Licenses/DLSS"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_DLSS_LICENSE>" "$<TARGET_FILE_DIR:${target}>/Licenses/DLSS/LICENSE.txt"
            COMMAND_EXPAND_LISTS
            VERBATIM)
    endif()

    if(MIKOTO_AFTERMATH_SDK_ROOT AND WIN32 AND MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
       NOT CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_PROPERTY:Mikoto,MIKOTO_AFTERMATH_RUNTIME>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()

    if(ANDROID)
        mikoto_deploy_android(${target})
    elseif(APPLE)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "@loader_path")
    elseif(UNIX)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
endfunction()
