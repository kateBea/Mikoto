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

# The C++ API reference. A project of its own, so it needs no compiler:
#
#     cmake -S Docs -B build/docs
#     MikotoDocs         the site, in <build>/html
#     MikotoDocsCheck    lists the classes, structs and enums without a description
#
# Comments with /** */ in public parts of headers go into the site; // is for notes and stays out.

cmake_minimum_required(VERSION 3.25)
project(MikotoDocs VERSION 1.0 LANGUAGES NONE)

find_package(Doxygen 1.11 REQUIRED)
include(FetchContent)

FetchContent_Declare(mikoto_docs_theme
    GIT_REPOSITORY https://github.com/jothepro/doxygen-awesome-css.git
    GIT_TAG v2.5.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(mikoto_docs_theme)

set(MIKOTO_DOCS_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}")
set(MIKOTO_DOCS_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}")
set(MIKOTO_DOCS_THEME "${mikoto_docs_theme_SOURCE_DIR}")
cmake_path(GET CMAKE_CURRENT_SOURCE_DIR PARENT_PATH MIKOTO_DOCS_REPOSITORY)

# Doxygen's own page header with the theme's switches added.
execute_process(COMMAND "${DOXYGEN_EXECUTABLE}" -w html header.html footer.html style.css
    WORKING_DIRECTORY "${MIKOTO_DOCS_OUTPUT}" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${MIKOTO_DOCS_OUTPUT}/header.html" header)
file(READ "${MIKOTO_DOCS_SOURCE}/Scripts.html" scripts)
string(REPLACE "</head>" "${scripts}</head>" header "${header}")
file(WRITE "${MIKOTO_DOCS_OUTPUT}/header.html" "${header}")

configure_file("${MIKOTO_DOCS_SOURCE}/Doxyfile.in" "${MIKOTO_DOCS_OUTPUT}/Doxyfile" @ONLY)
configure_file("${MIKOTO_DOCS_SOURCE}/Doxyfile.check.in" "${MIKOTO_DOCS_OUTPUT}/Doxyfile.check" @ONLY)

add_custom_target(MikotoDocs
    COMMAND Doxygen::doxygen "${MIKOTO_DOCS_OUTPUT}/Doxyfile"
    WORKING_DIRECTORY "${MIKOTO_DOCS_REPOSITORY}"
    COMMENT "Writing the API reference to ${MIKOTO_DOCS_OUTPUT}/html"
    VERBATIM)

add_custom_target(MikotoDocsCheck
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${MIKOTO_DOCS_OUTPUT}/check"
    COMMAND Doxygen::doxygen "${MIKOTO_DOCS_OUTPUT}/Doxyfile.check"
    COMMAND "${CMAKE_COMMAND}" "-DLOG=${MIKOTO_DOCS_OUTPUT}/check.log" "-DSOURCE=${MIKOTO_DOCS_REPOSITORY}"
        -P "${MIKOTO_DOCS_SOURCE}/Report.cmake"
    WORKING_DIRECTORY "${MIKOTO_DOCS_REPOSITORY}"
    COMMENT "Looking for what the API reference doesn't describe"
    VERBATIM)
