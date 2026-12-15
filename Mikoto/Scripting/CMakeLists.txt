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
# turns it into the C ABI, the engine thunks, the Lua usertypes, the C# layer, the header of
# native script modules and the API reference; the hand-written engine side is Api/Sources.
add_subdirectory(Tools/ScriptApiGen)

set(MIKOTO_SCRIPT_API_SCHEMA "${CMAKE_CURRENT_SOURCE_DIR}/Api/ScriptApi.yaml")
set(MIKOTO_SCRIPT_API_GENERATED "${CMAKE_BINARY_DIR}/Generated/ScriptApi" CACHE INTERNAL "Generated scripting API")
set(MIKOTO_SCRIPT_API_ENGINE_SOURCES
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptApi.g.cc"
    "${MIKOTO_SCRIPT_API_GENERATED}/LuaScriptApi.g.cc")
set(MIKOTO_SCRIPT_API_OUTPUTS
    ${MIKOTO_SCRIPT_API_ENGINE_SOURCES}
    "${MIKOTO_SCRIPT_API_GENERATED}/MikotoScriptAbi.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/ScriptApiImplementation.g.hh"
    "${MIKOTO_SCRIPT_API_GENERATED}/LuaScriptApi.g.hh"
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
add_subdirectory(Tools/HeaderTool)

target_sources(Mikoto PRIVATE ${SOURCE_FILES} ${MIKOTO_SCRIPT_API_ENGINE_SOURCES})
# Public: scripting headers that editor code includes use the generated ABI.
target_include_directories(Mikoto PUBLIC "${MIKOTO_SCRIPT_API_GENERATED}")

if(MSVC)
    # The sol2 Lua bindings ( SceneBinding.cc ) instantiate enough templates to pass 32 767
    # COFF sections. A regular object stores a symbol's section number as a signed 16-bit
    # value, so the linker then rejects the library ( LNK1235 ) although the compiler only
    # stops at 65 279 ( C1128 ). /bigobj gives the object 32-bit section numbers, as in Scene.
    # https://learn.microsoft.com/en-us/cpp/build/reference/bigobj-increase-number-of-sections-in-dot-obj-file
    set_property(SOURCE ${SOURCE_FILES} ${MIKOTO_SCRIPT_API_ENGINE_SOURCES} TARGET_DIRECTORY Mikoto
        APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
target_compile_definitions(Mikoto PRIVATE MIKOTO_NATIVE_CMAKE_COMMAND="${CMAKE_COMMAND}")


include("${CMAKE_CURRENT_SOURCE_DIR}/Dotnet.cmake")
