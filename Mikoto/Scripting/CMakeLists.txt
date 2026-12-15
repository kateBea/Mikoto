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

file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc)

target_sources(Mikoto PRIVATE ${SOURCE_FILES})

if(MSVC)
    # The sol2 Lua bindings ( SceneBinding.cc ) instantiate enough templates to pass 32 767
    # COFF sections. A regular object stores a symbol's section number as a signed 16-bit
    # value, so the linker then rejects the library ( LNK1235 ) although the compiler only
    # stops at 65 279 ( C1128 ). /bigobj gives the object 32-bit section numbers, as in Scene.
    # https://learn.microsoft.com/en-us/cpp/build/reference/bigobj-increase-number-of-sections-in-dot-obj-file
    set_property(SOURCE ${SOURCE_FILES} TARGET_DIRECTORY Mikoto
        APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
target_compile_definitions(Mikoto PRIVATE MIKOTO_NATIVE_CMAKE_COMMAND="${CMAKE_COMMAND}")


include("${CMAKE_CURRENT_SOURCE_DIR}/Dotnet.cmake")
