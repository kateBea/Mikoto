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

# cmake -DLOG=<Doxygen's warnings> -DSOURCE=<repository> -P Report.cmake
#
# Prints the types without a description and the comments Doxygen can't read. Functions without one are
# only counted: a name such as GetWidth says enough.

file(STRINGS "${LOG}" warnings)
set(types 0)
set(members 0)
set(mistakes 0)

foreach(warning IN LISTS warnings)
    string(REPLACE "${SOURCE}/" "" warning "${warning}")

    if(warning MATCHES "Compound .*< .* is not documented")
        # A template specialized for a type: the template itself is described.
    elseif(warning MATCHES "Compound .* is not documented")
        math(EXPR types "${types} + 1")
        message("${warning}")
    elseif(warning MATCHES "Member .* is not documented")
        math(EXPR members "${members} + 1")
    elseif(warning MATCHES "warning:|error:")
        math(EXPR mistakes "${mistakes} + 1")
        message("${warning}")
    endif()
endforeach()

message("${types} types without a description, ${mistakes} comments with a mistake, ${members} members left to their names.")
