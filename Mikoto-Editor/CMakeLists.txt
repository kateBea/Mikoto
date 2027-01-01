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

project(MikotoEditor
        VERSION 1.0
        LANGUAGES CXX)

option(MIKOTO_EDITOR_TRACY_VIEWER "Embed the Tracy profiler in the editor" ON)

file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc)
# The Tracy viewer's source builds in MikotoTracyViewer ( CMake/TracyViewer.cmake ), with Tracy's
# private includes and definitions, never in the editor itself.
list(REMOVE_ITEM SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/Sources/TracyViewer.cc")
if(NOT MIKOTO_EDITOR_TRACY_VIEWER)
    list(REMOVE_ITEM SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/Sources/InstrumentationPanel.cc")
endif()

# Keep a console during startup debugging. This option selects both the entry
# point and linker subsystem so WinMain can be restored with one switch.
option(MIKOTO_EDITOR_USE_WINMAIN "Launch the Windows editor without a console" OFF)
if(WIN32 AND MIKOTO_EDITOR_USE_WINMAIN)
    add_executable(${PROJECT_NAME} WIN32 ${SOURCE_FILES})
    target_compile_definitions(${PROJECT_NAME} PRIVATE MIKOTO_EDITOR_USE_WINMAIN=1)
else()
    add_executable(${PROJECT_NAME} ${SOURCE_FILES})
    set_target_properties(${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE FALSE)
    target_compile_definitions(${PROJECT_NAME} PRIVATE MIKOTO_EDITOR_USE_WINMAIN=0)
endif()

# How it is given to others ( CMake/Distribution.cmake ): the title bar doesn't name the build type.
option(MIKOTO_DISTRIBUTION "Build the editor for others to use" OFF)
target_compile_definitions(${PROJECT_NAME} PRIVATE "$<$<BOOL:${MIKOTO_DISTRIBUTION}>:MIKOTO_DISTRIBUTION>")

if(MSVC)
    # Inline functions that a file doesn't use stay out of its object file, as in the engine.
    target_compile_options(${PROJECT_NAME} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/Zc:inline>")

    # These instantiate templates for every component: more sections than a normal object file can number.
    set_property(SOURCE Sources/InspectorPanel.cc Sources/ComponentCatalog.cc
        APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
 
# The editor's own files are in Resources, deployed to Resources/Editor beside the executable; its
# configuration, Resources/app-config.toml, goes next to the executable itself.
# The executable embeds the branding folder's Mikoto.ico through the folder's Editor.rc.in at build
# time ( Windows only reads an executable's icon from its resources ); the window and
# title-bar icon is picked at startup by [visual] logo in the configuration.
set(MIKOTO_EDITOR_BRANDING "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Branding")
set(MIKOTO_EDITOR_ICON_ICO "${MIKOTO_EDITOR_BRANDING}/Mikoto.ico")
set(MIKOTO_EDITOR_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/app-config.toml")

foreach(branding IN ITEMS MIKOTO_EDITOR_ICON_ICO MIKOTO_EDITOR_BRANDING MIKOTO_EDITOR_CONFIG)
    if(NOT EXISTS "${${branding}}")
        message(FATAL_ERROR "${branding} does not exist: ${${branding}}")
    endif()
endforeach()

if(WIN32)
    enable_language(RC)
    configure_file("${MIKOTO_EDITOR_BRANDING}/Editor.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/Editor.rc" @ONLY)

    # Recompile the embedded icon when the ICO changes, even if the RC template does not.
    set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/Editor.rc" APPEND PROPERTY
        OBJECT_DEPENDS "${MIKOTO_EDITOR_ICON_ICO}")
    target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Editor.rc")
endif()

# The application owns its module requirements. Mikoto resolves dependencies
# and compiles the union requested by its consumers. FetchContent also limits
# downloads to that union, vcpkg installs the project's pinned manifest.
mikoto_use_modules(${PROJECT_NAME} PRIVATE
    Core
    Animation
    Assets
    Audio
    Graphics
    ImGui
    Material
    Multiplayer
    Networking
    Physics
    Project
    Scene
    Scripting
    Text
)
# MaterialX: .mtlx documents are imported into Mikoto material graphs. Editor
# only: the runtime reads Mikoto's own material files. The data library ( node definitions
# and their node-graph implementations ) is deployed under Resources/MaterialX. No shader
# generator is built: the noise library was ported to Slang ( MaterialXNoise_Helpers.slang ).
if(MIKOTO_USE_VCPKG)
    find_package(MaterialX CONFIG REQUIRED)
    set(MIKOTO_MATERIALX_LIBRARIES "${MATERIALX_STDLIB_DIR}")
else()
    include(FetchContent)
    set(MATERIALX_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_VIEWER OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GRAPH_EDITOR OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_RENDER OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GEN_GLSL OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GEN_OSL OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GEN_MDL OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GEN_MSL OFF CACHE BOOL "" FORCE)
    set(MATERIALX_BUILD_GEN_SLANG OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(materialx
        GIT_REPOSITORY https://github.com/AcademySoftwareFoundation/MaterialX.git
        GIT_TAG v1.39.5
    )
    FetchContent_MakeAvailable(materialx)
    # MaterialXFormat bundles a modified pugixml; keep it out of the pugi namespace that
    # assimp's pugixml uses ( the vcpkg overlay port does the same ).
    target_compile_definitions(MaterialXFormat PRIVATE pugi=MaterialX_pugi)
    set(MIKOTO_MATERIALX_LIBRARIES "${materialx_SOURCE_DIR}/libraries")
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE MaterialXCore MaterialXFormat)

# Alembic: groom curves are imported into cooked .mkgroom files. Editor only: the
# runtime reads the cooked grooms. Without it the importer reports that it is missing.
if(MIKOTO_USE_VCPKG)
    find_package(Alembic CONFIG REQUIRED)
else()
    find_package(Alembic CONFIG QUIET)
endif()
if(Alembic_FOUND)
    target_link_libraries(${PROJECT_NAME} PRIVATE Alembic::Alembic)
    target_compile_definitions(${PROJECT_NAME} PRIVATE MIKOTO_EDITOR_ALEMBIC=1)
endif()

# FLIP ( NVIDIA, BSD-3-Clause ): the perceptual image difference the Reference Renders panel
# compares a render against its golden image with. One header, used on the CPU; vcpkg has no
# port, so the header is fetched at a pinned commit for every build.
# https://github.com/NVlabs/flip
include("${CMAKE_SOURCE_DIR}/CMake/Download.cmake")
set(mikoto_flip_directory "${CMAKE_BINARY_DIR}/_deps/mikoto_flip-src")
mikoto_download(
    "https://raw.githubusercontent.com/NVlabs/flip/6540b718977062a930874cd054e82b866a2e8a70/src/cpp/FLIP.h"
    "${mikoto_flip_directory}/FLIP.h" c6dfe508adb7802a9f602114ece3d822dccb739ba389b97320c91cf2b1ddbc07)
target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE "${mikoto_flip_directory}")

# FLIP's per-pixel loops are OpenMP-parallel ( #pragma omp parallel for over int rows, which MSVC's
# OpenMP 2.0 accepts ). Only the file that includes it is built with OpenMP. The flag is set by
# compiler rather than through FindOpenMP, whose test project fails to configure under vcpkg's
# toolchain; elsewhere the pragmas are ignored and FLIP runs on one thread.
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # cl links its OpenMP runtime ( vcomp ) by itself.
    set_source_files_properties(Sources/ImageComparison.cc PROPERTIES COMPILE_OPTIONS "/openmp")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(Sources/ImageComparison.cc PROPERTIES COMPILE_OPTIONS "-fopenmp")
    target_link_libraries(${PROJECT_NAME} PRIVATE gomp)
endif()

# Blast ( NVIDIA, BSD-3-Clause ) cuts meshes into pieces for things that break. Only the file that uses it sees its headers.
# The root CMakeLists.txt adds the library, once the engine has fetched the repository it lies in.
target_link_libraries(${PROJECT_NAME} PRIVATE "$<LINK_ONLY:MikotoBlast>")

foreach(requirement IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS)
    set_property(SOURCE Sources/MeshFracturer.cc APPEND PROPERTY
        ${requirement} "$<TARGET_PROPERTY:MikotoBlast,INTERFACE_${requirement}>")
endforeach()

if(MIKOTO_EDITOR_TRACY_VIEWER)
    include("${CMAKE_SOURCE_DIR}/CMake/TracyViewer.cmake")
    target_link_libraries(${PROJECT_NAME} PRIVATE MikotoTracyViewer)
    target_compile_definitions(${PROJECT_NAME} PRIVATE MIKOTO_EDITOR_TRACY_VIEWER)
endif()

# Editor-specific includes
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(${PROJECT_NAME} PROPERTIES PROJECT_LABEL "Mikoto-Editor")

include("${CMAKE_SOURCE_DIR}/CMake/Deployment.cmake")

mikoto_deploy_application(${PROJECT_NAME})

# The editor's own files, beside the engine's.
mikoto_deploy_folder(${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/Resources" Resources/Editor MikotoEditorResources.manifest "^(app-config.toml$|Icons/Sources/)")

add_custom_command(TARGET ${PROJECT_NAME}Resources POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${MIKOTO_EDITOR_CONFIG}" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/app-config.toml"
    # The MaterialX data library ( see above ), on every build: a post-build step of the editor
    # would only restore it when the executable relinks.
    COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
        "${MIKOTO_MATERIALX_LIBRARIES}" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Resources/MaterialX/libraries"
    # What agents read through the MCP server besides the Assistant's own files: the engine's guides.
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Resources/Editor/Assistant/Docs"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_SOURCE_DIR}/Mikoto/Scripting/Scripting.md" "${CMAKE_SOURCE_DIR}/FEATURE.md"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Resources/Editor/Assistant/Docs"
    VERBATIM)

# The scripting API reference is generated with the engine, so it is copied once the generator ran.
add_custom_target(${PROJECT_NAME}AssistantDocs
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_BINARY_DIR}/Generated/ScriptApi/ScriptingApi.md"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Resources/Editor/Assistant/Docs"
    VERBATIM)
add_dependencies(${PROJECT_NAME}AssistantDocs ${PROJECT_NAME}Resources MikotoScriptApi)
add_dependencies(${PROJECT_NAME} ${PROJECT_NAME}AssistantDocs)
