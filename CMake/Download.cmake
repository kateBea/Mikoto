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

# Seconds to wait before each new try. GitHub refuses downloads from shared machines, as those of the
# CI are, with "429 Too Many Requests" for some minutes.
set(MIKOTO_DOWNLOAD_WAITS 5 15 60 120 240 CACHE INTERNAL "")

# Downloads one file, checks it, and tries again when the server refuses. Does nothing when the file
# is there already.
#
# The checksum is compared here, because file(DOWNLOAD) with EXPECTED_HASH stops the configuration at
# the first failure, whatever STATUS says.
function(mikoto_download url destination sha256)
    if(EXISTS "${destination}")
        file(SHA256 "${destination}" actual)
        if(actual STREQUAL sha256)
            return()
        endif()
    endif()

    get_filename_component(name "${destination}" NAME)
    get_filename_component(directory "${destination}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    set(partial "${destination}.part")

    foreach(wait IN ITEMS 0 LISTS MIKOTO_DOWNLOAD_WAITS)
        if(wait GREATER 0)
            message(STATUS "Cannot download ${name} (${status}), next try in ${wait} s")
            execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep ${wait})
        endif()

        file(DOWNLOAD "${url}" "${partial}" STATUS status TLS_VERIFY ON TIMEOUT 180)
        list(GET status 0 result)

        if(result EQUAL 0)
            file(SHA256 "${partial}" actual)
            if(NOT actual STREQUAL sha256)
                file(REMOVE "${partial}")
                message(FATAL_ERROR "${url} is not the expected file: its SHA-256 is ${actual} instead of ${sha256}")
            endif()

            file(RENAME "${partial}" "${destination}")
            return()
        endif()
    endforeach()

    file(REMOVE "${partial}")
    message(FATAL_ERROR "Cannot download ${url}: ${status}")
endfunction()
