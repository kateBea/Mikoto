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


# RmlUi: HTML/CSS-like game UI ( RML documents, RCSS styles, data bindings ), drawn through
# Mikoto's frame graph by Ui/RmlRenderInterface. FreeType renders its fonts; Mikoto's own
# script API drives it, so RmlUi's Lua plugin stays off.
# https://github.com/mikke89/RmlUi
if(MIKOTO_USE_VCPKG)
    find_package(RmlUi CONFIG REQUIRED)

    target_link_libraries(Mikoto PUBLIC RmlUi::RmlUi)
else()
    set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
    set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
    set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
    set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
    set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
    set(RMLUI_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(rmlui
        GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
        GIT_TAG 6.3
    )
    FetchContent_MakeAvailable(rmlui)

    target_link_libraries(Mikoto PUBLIC RmlUi::RmlUi)
endif()

# MD4C reads Markdown ( Ui/Markdown.hh ). It's one C file, compiled here; the Tracy viewer uses it, too.
# https://github.com/mity/md4c
FetchContent_Declare(mikoto_md4c
    URL https://codeload.github.com/mity/md4c/zip/65c6c9d72cebd9a731aaa5597414ce04d9ea5de3
    URL_HASH SHA256=7ccfe8e2df97c0135fed033c2db3119c67048b9eb720ea4e4c48a4a878695d07
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    # A folder without a CMakeLists.txt: only the file below is built.
    SOURCE_SUBDIR src/include)
FetchContent_MakeAvailable(mikoto_md4c)

add_library(MikotoMarkdown STATIC "${mikoto_md4c_SOURCE_DIR}/src/md4c.c")
target_include_directories(MikotoMarkdown PUBLIC "${mikoto_md4c_SOURCE_DIR}/src")
# The texts are UTF-8.
target_compile_definitions(MikotoMarkdown PRIVATE MD4C_USE_UTF8)
set_target_properties(MikotoMarkdown PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER Dependencies)

target_link_libraries(Mikoto PRIVATE MikotoMarkdown)
