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

# An option whose value in the file counts. CMake keeps the first value that an option ever had in a build folder, so that
# a new one in the file would do nothing there. One from the command line stays until the file changes.
function(mikoto_option name description value)
    if(DEFINED CACHE{${name}} AND NOT "$CACHE{${name}_IN_FILE}" STREQUAL "${value}")
        get_property(help CACHE ${name} PROPERTY HELPSTRING)

        if(NOT help MATCHES "command line")
            set(${name} ${value} CACHE BOOL "${description}" FORCE)
        endif()
    endif()

    option(${name} "${description}" ${value})
    set(${name}_IN_FILE "${value}" CACHE INTERNAL "What the file says about ${name}")
endfunction()
