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

# Copies a folder of resources beside an application: files that changed since the last time, and
# nothing else. A deployed file whose source is gone is removed, so a deleted or renamed one never
# stays in the build. Files made in the deployed copy ( a scene saved there ) are left alone.
#
# Inputs:
#   MIKOTO_SOURCE       the folder to copy
#   MIKOTO_DESTINATION  the application's folder
#   MIKOTO_FOLDER       the copy's path in it
#   MIKOTO_MANIFEST     the list of what was copied, "path|time and size of the source" a line
#   MIKOTO_EXCLUDE      a regular expression of paths to leave out; optional
cmake_minimum_required(VERSION 3.26)

if(NOT IS_DIRECTORY "${MIKOTO_SOURCE}")
    message(FATAL_ERROR "There are no resources in ${MIKOTO_SOURCE}")
endif()

file(GLOB_RECURSE _files RELATIVE "${MIKOTO_SOURCE}" LIST_DIRECTORIES false "${MIKOTO_SOURCE}/*")

# What an IDE builds from the demos' scripts isn't part of them.
list(FILTER _files EXCLUDE REGEX "/(bin|obj)/(Debug|Release)/")

if(MIKOTO_EXCLUDE)
    list(FILTER _files EXCLUDE REGEX "${MIKOTO_EXCLUDE}")
endif()

set(_paths "")
set(_entries "")

foreach(_file IN LISTS _files)
    file(TIMESTAMP "${MIKOTO_SOURCE}/${_file}" _time "%s" UTC)
    file(SIZE "${MIKOTO_SOURCE}/${_file}" _size)
    list(APPEND _paths "${MIKOTO_FOLDER}/${_file}")
    list(APPEND _entries "${MIKOTO_FOLDER}/${_file}|${_time} ${_size}")
endforeach()

set(_deployed "")

if(EXISTS "${MIKOTO_MANIFEST}")
    file(STRINGS "${MIKOTO_MANIFEST}" _deployed ENCODING UTF-8)
endif()

# Removed or renamed since the last time.
set(_gone "${_deployed}")
list(TRANSFORM _gone REPLACE "\\|.*$" "")

if(_gone AND _paths)
    list(REMOVE_ITEM _gone ${_paths})
endif()

set(_folders "")
set(_removed 0)

foreach(_path IN LISTS _gone)
    if(EXISTS "${MIKOTO_DESTINATION}/${_path}")
        file(REMOVE "${MIKOTO_DESTINATION}/${_path}")
        get_filename_component(_folder "${_path}" DIRECTORY)
        list(APPEND _folders "${_folder}")
        math(EXPR _removed "${_removed} + 1")
    endif()
endforeach()

list(REMOVE_DUPLICATES _folders)

foreach(_folder IN LISTS _folders)
    while(_folder)
        file(GLOB _left "${MIKOTO_DESTINATION}/${_folder}/*")

        if(_left)
            break()
        endif()

        file(REMOVE_RECURSE "${MIKOTO_DESTINATION}/${_folder}")
        get_filename_component(_folder "${_folder}" DIRECTORY)
    endwhile()
endforeach()

# New or changed, or missing from the copy.
set(_changed "${_entries}")

if(_changed AND _deployed)
    list(REMOVE_ITEM _changed ${_deployed})
endif()

foreach(_file IN LISTS _files)
    if(NOT EXISTS "${MIKOTO_DESTINATION}/${MIKOTO_FOLDER}/${_file}")
        list(APPEND _changed "${MIKOTO_FOLDER}/${_file}|")
    endif()
endforeach()

list(TRANSFORM _changed REPLACE "\\|.*$" "")
list(REMOVE_DUPLICATES _changed)
list(LENGTH _changed _copied)
string(LENGTH "${MIKOTO_FOLDER}/" _prefix)

foreach(_path IN LISTS _changed)
    string(SUBSTRING "${_path}" ${_prefix} -1 _file)
    get_filename_component(_folder "${MIKOTO_DESTINATION}/${_path}" DIRECTORY)
    file(MAKE_DIRECTORY "${_folder}")
    file(COPY_FILE "${MIKOTO_SOURCE}/${_file}" "${MIKOTO_DESTINATION}/${_path}" ONLY_IF_DIFFERENT)
endforeach()

list(JOIN _entries "\n" _manifest)
file(WRITE "${MIKOTO_MANIFEST}" "${_manifest}\n")

if(_copied OR _removed)
    message(STATUS "${MIKOTO_FOLDER}: ${_copied} files copied, ${_removed} removed")
endif()
