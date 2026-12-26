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

include_guard(GLOBAL)

include(FetchContent)

# NVIDIA Blast's authoring library, which cuts meshes into pieces ( Sources/MeshFracturer.cc ). Editor only: games
# read the pieces. It lies in the PhysX repository; its own build needs NVIDIA's tools, so its sources are built here.
# https://github.com/NVIDIA-Omniverse/PhysX/tree/main/blast ( BSD-3-Clause )
#
# Two files are changed on the way into the build folder:
#   NvBlastExtAuthoring.cpp            names a mesh cleaner that needs Boost and that nobody calls here
#   NvBlastExtAuthoringCutoutImpl.cpp  destroys vectors twice, which only the standard library of Visual Studio forgives
function(mikoto_patch_blast source destination)
    file(READ "${source}" text)
    string(REGEX REPLACE "#include \"NvBlastExtAuthoringMeshCleanerImpl.h\"" "" text "${text}")
    string(REPLACE "return new MeshCleanerImpl;" "return nullptr;" text "${text}")
    string(REGEX REPLACE "[a-z]+(\\[i\\])?->~vector<POINT2D>\\(\\)[;]" "" text "${text}")
    file(CONFIGURE OUTPUT "${destination}" CONTENT "@text@" @ONLY)
endfunction()

# Call it after the engine's folder has been added: that is where PhysX is fetched.
function(mikoto_add_blast)
    FetchContent_GetProperties(PhysX SOURCE_DIR repository POPULATED physx_is_here)

    if(NOT physx_is_here)
        # Only its files: the folder that would be added has no CMakeLists.txt.
        FetchContent_Declare(MikotoBlast
            GIT_REPOSITORY https://github.com/NVIDIA-Omniverse/PhysX.git
            GIT_TAG ovphysx-0.5.11
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR blast
        )
        FetchContent_MakeAvailable(MikotoBlast)
        FetchContent_GetProperties(MikotoBlast SOURCE_DIR repository)
    endif()

    set(blast "${repository}/blast")
    set(sdk "${blast}/source/sdk")
    set(authoring "${sdk}/extensions/authoring")
    set(patched "${CMAKE_BINARY_DIR}/_deps/mikoto_blast")

    if(NOT EXISTS "${authoring}/NvBlastExtAuthoring.cpp")
        message(FATAL_ERROR "Blast's sources are not in ${blast}")
    endif()

    file(GLOB sources CONFIGURE_DEPENDS
        "${authoring}/*.cpp"
        "${authoring}/VHACD/src/*.cpp"
        "${sdk}/extensions/authoringCommon/*.cpp"
        "${sdk}/common/*.cpp"
        "${sdk}/globals/*.cpp"
        "${sdk}/lowlevel/*.cpp")
    list(REMOVE_ITEM sources "${authoring}/NvBlastExtAuthoringMeshCleanerImpl.cpp")

    foreach(name IN ITEMS NvBlastExtAuthoring NvBlastExtAuthoringCutoutImpl)
        list(REMOVE_ITEM sources "${authoring}/${name}.cpp")
        mikoto_patch_blast("${authoring}/${name}.cpp" "${patched}/${name}.cpp")
        list(APPEND sources "${patched}/${name}.cpp")
    endforeach()

    add_library(MikotoBlast STATIC ${sources})
    target_include_directories(MikotoBlast
        SYSTEM INTERFACE
            "${blast}/include/shared/NvFoundation"
            "${blast}/include/lowlevel"
            "${blast}/include/globals"
            "${blast}/include/extensions/authoring"
            "${blast}/include/extensions/authoringCommon"
        PRIVATE
            "${blast}/include/shared/NvFoundation"
            "${blast}/include/lowlevel"
            "${blast}/include/globals"
            "${blast}/include/extensions/assetutils"
            "${blast}/include/extensions/authoring"
            "${blast}/include/extensions/authoringCommon"
            "${blast}/source/shared/NsFoundation/include"
            "${sdk}/common"
            "${sdk}/globals"
            "${sdk}/lowlevel"
            "${sdk}/extensions/authoringCommon"
            "${authoring}"
            "${authoring}/VHACD/inc"
            "${authoring}/VHACD/public")

    # Its headers want exactly one of _DEBUG and NDEBUG, and only Visual Studio's debug libraries define the first.
    if(NOT MSVC)
        target_compile_definitions(MikotoBlast PUBLIC "$<$<CONFIG:Debug>:_DEBUG>")
        target_compile_options(MikotoBlast PRIVATE -w)
    else()
        target_compile_options(MikotoBlast PRIVATE /W0 /bigobj)
        target_compile_definitions(MikotoBlast PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    endif()

    # Some of its files use these without including them, and count on another header to do it.
    target_precompile_headers(MikotoBlast PRIVATE
        <algorithm> <cmath> <cstdint> <cstdio> <cstring> <functional> <limits> <memory> <string> <vector>)

    set_target_properties(MikotoBlast PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        FOLDER "Dependencies"
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF)
endfunction()
