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

# DCC volume interchange is a CPU authoring dependency, independent of graphics backends.
if(MIKOTO_ENABLE_OPENVDB)
    find_package(OpenVDB CONFIG QUIET)
    if(NOT TARGET OpenVDB::openvdb)
        find_package(OpenVDB REQUIRED)
    endif()
    target_link_libraries(Mikoto PUBLIC OpenVDB::openvdb)
    # OpenVDB's vcpkg Find module discovers compression libraries but omits
    # them from its static imported target. Carry their transitive targets
    # through Mikoto so editor/runtime executables resolve compressed VDB I/O.
    get_target_property(mikoto_openvdb_type OpenVDB::openvdb TYPE)
    if(mikoto_openvdb_type STREQUAL "STATIC_LIBRARY")
        if(OpenVDB_USES_BLOSC)
            foreach(mikoto_blosc_target IN ITEMS blosc_static Blosc::blosc blosc)
                if(TARGET ${mikoto_blosc_target})
                    target_link_libraries(Mikoto PUBLIC ${mikoto_blosc_target})
                    break()
                endif()
            endforeach()
        endif()
        if(OpenVDB_USES_ZLIB)
            target_link_libraries(Mikoto PUBLIC ZLIB::ZLIB)
        endif()
    endif()
    unset(mikoto_openvdb_type)
    unset(mikoto_blosc_target)
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_OPENVDB=1)
else()
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_OPENVDB=0)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../CMake/NRD.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/../../CMake/OIDN.cmake")
