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

# Optional CoreCLR hosting. Consume the installed .NET SDK's official native
# hosting pack; do not fetch/build the legacy standalone Mono runtime.
option(MIKOTO_ENABLE_DOTNET_SCRIPTING "Enable C# scripting through CoreCLR/hostfxr" OFF)
target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_DOTNET_SCRIPTING=$<BOOL:${MIKOTO_ENABLE_DOTNET_SCRIPTING}>)

if(NOT MIKOTO_ENABLE_DOTNET_SCRIPTING)
    return()
endif()


# The scripting assemblies target net10.0 ( Dotnet/Mikoto.ScriptCore.csproj ). A newer SDK
# still builds that target framework, and a newer nethost still locates hostfxr for a net10.0
# runtime config, so the SDK and the native hosting pack only need this major version or newer.
# https://learn.microsoft.com/dotnet/core/versions/selection
set(MIKOTO_DOTNET_MINIMUM_VERSION 10)

# Scripting with C# uses dotnet projects
find_program(MIKOTO_DOTNET_EXECUTABLE NAMES dotnet REQUIRED)

execute_process(COMMAND "${MIKOTO_DOTNET_EXECUTABLE}" --list-sdks
    OUTPUT_VARIABLE mikoto_dotnet_sdks RESULT_VARIABLE mikoto_dotnet_sdk_status)

# Each line reads "<version> [<install folder>]".
set(mikoto_dotnet_sdk_found FALSE)
string(REPLACE "\n" ";" mikoto_dotnet_sdk_lines "${mikoto_dotnet_sdks}")

foreach(line IN LISTS mikoto_dotnet_sdk_lines)
    if(line MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)" AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL MIKOTO_DOTNET_MINIMUM_VERSION)
        set(mikoto_dotnet_sdk_found TRUE)
    endif()
endforeach()

if(NOT mikoto_dotnet_sdk_status EQUAL 0 OR NOT mikoto_dotnet_sdk_found)
    message(FATAL_ERROR "C# scripting requires the .NET ${MIKOTO_DOTNET_MINIMUM_VERSION} SDK or newer (the runtime alone is insufficient). Install the SDK or disable MIKOTO_ENABLE_DOTNET_SCRIPTING.")
endif()

get_filename_component(mikoto_dotnet_real "${MIKOTO_DOTNET_EXECUTABLE}" REALPATH)
get_filename_component(mikoto_dotnet_root "${mikoto_dotnet_real}" DIRECTORY)

set(MIKOTO_DOTNET_ROOT "${mikoto_dotnet_root}" CACHE PATH ".NET SDK installation containing packs/")

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$" OR CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64")
    set(mikoto_dotnet_arch arm64)
else()
    set(mikoto_dotnet_arch x64)
endif()

if(WIN32)
    set(mikoto_dotnet_os win)
elseif(APPLE)
    set(mikoto_dotnet_os osx)
elseif(UNIX)
    set(mikoto_dotnet_os linux)
else()
    message(FATAL_ERROR "Unsupported CoreCLR host platform.")
endif()

# Microsoft's SDKs name the native hosting pack after the platform ( linux-x64 ). Distributions
# that build .NET themselves name it after their release ( ubuntu.26.04-x64, fedora.43-x64 ).
# https://learn.microsoft.com/dotnet/core/rid-catalog
set(mikoto_dotnet_portable_rid "${mikoto_dotnet_os}-${mikoto_dotnet_arch}")
set(MIKOTO_DOTNET_RID "" CACHE STRING ".NET runtime identifier of the native hosting pack; empty finds the installed one")

if(MIKOTO_DOTNET_RID AND NOT MIKOTO_DOTNET_RID STREQUAL mikoto_dotnet_portable_rid)
    set(mikoto_dotnet_rids "${MIKOTO_DOTNET_RID}")
else()
    set(mikoto_dotnet_rids "${mikoto_dotnet_portable_rid}")

    if(mikoto_dotnet_os STREQUAL "linux")
        set(mikoto_dotnet_pack_prefix "${MIKOTO_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.")
        file(GLOB mikoto_dotnet_release_rids LIST_DIRECTORIES TRUE "${mikoto_dotnet_pack_prefix}*-${mikoto_dotnet_arch}")
        list(TRANSFORM mikoto_dotnet_release_rids REPLACE "^.*/Microsoft\\.NETCore\\.App\\.Host\\." "")
        
        # Packs for other platforms, which NuGet or a cross build can add.
        list(FILTER mikoto_dotnet_release_rids EXCLUDE REGEX "^(linux|win|osx)-")
        list(SORT mikoto_dotnet_release_rids COMPARE NATURAL ORDER DESCENDING)
        list(APPEND mikoto_dotnet_rids ${mikoto_dotnet_release_rids})
    endif()
endif()

if(WIN32)
    # The SDK's static libnethost.lib uses the release CRT and iterator ABI.
    # Use the DLL import library so Debug builds retain Mikoto's own CRT settings.
    set(mikoto_nethost_files nethost.h nethost.lib nethost.dll)
else()
    set(mikoto_nethost_files nethost.h libnethost.a)
endif()

# The newest complete pack at or above the minimum version, of the first identifier that has one.
# These are no cache variables: an update of the SDK removes the folder they point to.
set(mikoto_dotnet_native "")
set(mikoto_dotnet_pack_version "")

foreach(rid IN LISTS mikoto_dotnet_rids)
    file(GLOB mikoto_dotnet_pack_folders LIST_DIRECTORIES TRUE
        "${MIKOTO_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.${rid}/*")

    foreach(folder IN LISTS mikoto_dotnet_pack_folders)
        get_filename_component(version "${folder}" NAME)
        set(native "${folder}/runtimes/${rid}/native")
        set(is_complete TRUE)

        foreach(file IN LISTS mikoto_nethost_files)
            if(NOT EXISTS "${native}/${file}")
                set(is_complete FALSE)
            endif()
        endforeach()

        if(is_complete AND version VERSION_GREATER_EQUAL MIKOTO_DOTNET_MINIMUM_VERSION
           AND (NOT mikoto_dotnet_native OR version VERSION_GREATER mikoto_dotnet_pack_version))
            set(mikoto_dotnet_native "${native}")
            set(mikoto_dotnet_pack_version "${version}")
        endif()
    endforeach()

    if(mikoto_dotnet_native)
        break()
    endif()
endforeach()

if(NOT mikoto_dotnet_native)
    list(JOIN mikoto_dotnet_rids ", " mikoto_dotnet_rids)
    message(FATAL_ERROR "Missing a .NET ${MIKOTO_DOTNET_MINIMUM_VERSION} or newer native hosting pack (Microsoft.NETCore.App.Host) for ${mikoto_dotnet_rids} under ${MIKOTO_DOTNET_ROOT}/packs. Set MIKOTO_DOTNET_ROOT or MIKOTO_DOTNET_RID if it is somewhere else.")
endif()

message(STATUS ".NET native hosting pack: ${mikoto_dotnet_native}")

if(WIN32)
    target_link_libraries(Mikoto PRIVATE "${mikoto_dotnet_native}/nethost.lib")
else()
    target_compile_definitions(Mikoto PRIVATE NETHOST_USE_AS_STATIC)
    target_link_libraries(Mikoto PRIVATE "${mikoto_dotnet_native}/libnethost.a" ${CMAKE_DL_LIBS})
endif()

target_include_directories(Mikoto PRIVATE "${mikoto_dotnet_native}")

# Build only Mikoto.ScriptCore, the C# side of the scripting API: Dotnet/Api by hand and
# ScriptApi.g.cs from ScriptApi.yaml. A project's own scripts are built by the editor
# ( ScriptBuilder.cc ), outside the native build.
set(mikoto_script_core_output "${CMAKE_CURRENT_BINARY_DIR}/script-core/$<CONFIG>")

add_custom_target(MikotoScriptCore
    COMMAND "${CMAKE_COMMAND}" -E env DOTNET_CLI_TELEMETRY_OPTOUT=1
        "${MIKOTO_DOTNET_EXECUTABLE}" build "${CMAKE_CURRENT_LIST_DIR}/Dotnet/Mikoto.ScriptCore.csproj"
        --configuration "$<IF:$<CONFIG:Debug>,Debug,Release>"
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/script-core-artifacts"
        --output "${mikoto_script_core_output}"
        "-p:MikotoScriptApiGenerated=${MIKOTO_SCRIPT_API_GENERATED}"
    COMMENT "Building Mikoto.ScriptCore, the C# scripting API (.NET 10)"
    VERBATIM)

add_dependencies(MikotoScriptCore MikotoScriptApi)
add_dependencies(Mikoto MikotoScriptCore)

foreach(app IN ITEMS MikotoEditor MikotoRuntime)
    if(NOT TARGET ${app})
        continue()
    endif()

    add_custom_target(${app}ScriptCoreStage
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${app}>/Resources/Scripting"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${mikoto_script_core_output}" "$<TARGET_FILE_DIR:${app}>/Resources/Scripting"
        DEPENDS MikotoScriptCore
        COMMENT "Staging C# assemblies for ${app}"
        VERBATIM)

    if(WIN32)
        add_custom_command(TARGET ${app}ScriptCoreStage POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${mikoto_dotnet_native}/nethost.dll" "$<TARGET_FILE_DIR:${app}>/nethost.dll"
            VERBATIM)
    endif()

    add_dependencies(${app} ${app}ScriptCoreStage)
endforeach()
