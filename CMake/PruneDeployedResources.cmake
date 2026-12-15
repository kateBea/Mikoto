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

# Removes deployed resources whose source is gone, before copy_directory runs. That copy only
# adds and overwrites, so a file deleted or renamed in Mikoto/Resources ( an old demo script )
# stayed in the build and broke what reads it ( the demo's C# build ). Only files an earlier
# deploy copied are removed: the manifest lists them, so files made in the deployed copy
# ( a demo's cache, a script created there ) stay.
#
# Inputs: MIKOTO_RESOURCE_SOURCE ( Mikoto/Resources ), MIKOTO_RESOURCE_DESTINATION ( where it
# is copied ), MIKOTO_RESOURCE_MANIFEST ( the list of what the last deploy copied ).
if(NOT IS_DIRECTORY "${MIKOTO_RESOURCE_SOURCE}")
    return()
endif()

file(GLOB_RECURSE _sources RELATIVE "${MIKOTO_RESOURCE_SOURCE}" LIST_DIRECTORIES false "${MIKOTO_RESOURCE_SOURCE}/*")

if(EXISTS "${MIKOTO_RESOURCE_MANIFEST}")
    file(STRINGS "${MIKOTO_RESOURCE_MANIFEST}" _deployed ENCODING UTF-8)

    if(_sources)
        list(REMOVE_ITEM _deployed ${_sources})
    endif()

    foreach(_file IN LISTS _deployed)
        if(EXISTS "${MIKOTO_RESOURCE_DESTINATION}/${_file}")
            file(REMOVE "${MIKOTO_RESOURCE_DESTINATION}/${_file}")
            message(STATUS "Removed a deployed resource whose source is gone: ${_file}")
        endif()
    endforeach()
endif()

list(JOIN _sources "\n" _manifest)
file(WRITE "${MIKOTO_RESOURCE_MANIFEST}" "${_manifest}\n")
