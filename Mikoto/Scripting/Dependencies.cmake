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

# Luau, the Lua the scripts run in: its machine, compiler, native code generator and type checker.
# vcpkg's package has no native code generator, so every build gets the source.
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(luau
    GIT_REPOSITORY https://github.com/luau-lang/luau.git
    GIT_TAG 658989e5a686c2983fc47bbf28c20a4733aef232 # 0.751
    SYSTEM
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(luau)

if(MIKOTO_USE_VCPKG)
    find_package(yaml-cpp CONFIG REQUIRED)
endif()

target_link_libraries(Mikoto PUBLIC
    Luau.VM
    Luau.Compiler
    Luau.CodeGen
    Luau.Analysis
    Luau.Config
    Luau.Ast
    Luau.Common
    yaml-cpp::yaml-cpp)
