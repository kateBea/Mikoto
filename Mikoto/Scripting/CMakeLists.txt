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

file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc Api/Sources/*.cc Behaviour/Sources/*.cc Game/Sources/*.cc)

# The scripting API is described once, in Api/ScriptApi.yaml. MikotoScriptApiGen
# turns it into the C ABI, the engine thunks, the Lua bindings and types, the C# layer, the header of
# native script modules and the API reference; the hand-written engine side is Api/Sources.
if(ANDROID)
    mikoto_import_host_tool(MikotoScriptApiGen Mikoto/Scripting/Tools/ScriptApiGen)
else()
    add_subdirectory(Tools/ScriptApiGen)
endif()

set(MIKOTO_SCRIPT_API_SCHEMA "${CMAKE_CURRENT_SOURCE_DIR}/Api/ScriptApi.yaml")
set(MIKOTO_SCRIPT_API_GENERATED "${CMAKE_BINARY_DIR}/Generated/ScriptApi" CACHE INTERNAL "Generated scripting API")
set(MIKOTO_SCRIPT_API_ENGINE_SOURCES
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptApi.g.cc"
    "${MIKOTO_SCRIPT_API_GENERATED}/LuaScriptApi.g.cc"
    "${MIKOTO_SCRIPT_API_GENERATED}/LuauTypes.g.cc"
    "${MIKOTO_SCRIPT_API_GENERATED}/AnimatableProperties.g.cc")
set(MIKOTO_SCRIPT_API_OUTPUTS
    ${MIKOTO_SCRIPT_API_ENGINE_SOURCES}
    "${MIKOTO_SCRIPT_API_GENERATED}/MikotoScriptAbi.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptApiImplementation.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/LuaScriptApi.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/mikoto.d.luau"
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptApi.g.cs"
    "${MIKOTO_SCRIPT_API_GENERATED}/MikotoScriptApi.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptingApi.md")

add_custom_command(
    OUTPUT ${MIKOTO_SCRIPT_API_OUTPUTS}
    COMMAND MikotoScriptApiGen "${MIKOTO_SCRIPT_API_SCHEMA}" "${MIKOTO_SCRIPT_API_GENERATED}"
    DEPENDS MikotoScriptApiGen "${MIKOTO_SCRIPT_API_SCHEMA}"
    COMMENT "Generating the scripting API from ScriptApi.yaml"
    VERBATIM)

add_custom_target(MikotoScriptApi DEPENDS ${MIKOTO_SCRIPT_API_OUTPUTS})
add_dependencies(Mikoto MikotoScriptApi)

# MikotoHeaderTool reads the reflection markers of a project's C++ scripts; the
# applications ship it in the native script SDK ( CMake/Deployment.cmake ).
if(NOT ANDROID)
    add_subdirectory(Tools/HeaderTool)
endif()

target_sources(Mikoto PRIVATE ${SOURCE_FILES} ${MIKOTO_SCRIPT_API_ENGINE_SOURCES})
# Public: scripting headers that editor code includes use the generated ABI.
target_include_directories(Mikoto PUBLIC "${MIKOTO_SCRIPT_API_GENERATED}")

target_compile_definitions(Mikoto PRIVATE MIKOTO_NATIVE_CMAKE_COMMAND="${CMAKE_COMMAND}")


include("${CMAKE_CURRENT_SOURCE_DIR}/Dotnet.cmake")
