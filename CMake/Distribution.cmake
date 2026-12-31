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

# The editor as a folder to give to somebody: what it needs to run, and nothing of the build around it. No other target
# builds it. The presets windows-distribution and linux-distribution are made for it, but it works with any of them:
#
#   cmake --build build/<preset> --target MikotoDistribution      makes build/<preset>/Distribution/Mikoto

option(MIKOTO_DISTRIBUTION_DEMOS "Put the demos into the distribution, about 2 GB" ON)

# An application goes into a folder of the distribution. More arguments leave out some of its resources.
function(mikoto_distribute target folder)
    set(output "$<TARGET_FILE_DIR:${target}>")

    # Copied as it is: installing a target would take away where it looks for its libraries on Linux.
    install(PROGRAMS "$<TARGET_FILE:${target}>" DESTINATION "${folder}" COMPONENT MikotoDistribution EXCLUDE_FROM_ALL)

    install(DIRECTORY "${output}/Resources" "${output}/Licenses" DESTINATION "${folder}"
        COMPONENT MikotoDistribution EXCLUDE_FROM_ALL
        USE_SOURCE_PERMISSIONS
        PATTERN ".cache" EXCLUDE
        PATTERN ".mikoto" EXCLUDE
        PATTERN "*.pdb" EXCLUDE
        ${ARGN})

    # The libraries that Deployment.cmake put beside it.
    install(CODE "
        file(GLOB libraries \"${output}/*.dll\" \"${output}/*.so*\" \"${output}/*.dylib\")
        file(INSTALL \${libraries} DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${folder}\" USE_SOURCE_PERMISSIONS)"
        COMPONENT MikotoDistribution EXCLUDE_FROM_ALL)
endfunction()

if(MIKOTO_DISTRIBUTION_DEMOS)
    set(left_out "")
else()
    # Only the list of their groups stays.
    set(left_out REGEX "/Resources/Editor/Demos/[^/.]+$" EXCLUDE)
endif()

mikoto_distribute(MikotoEditor "." ${left_out})

install(FILES "$<TARGET_FILE_DIR:MikotoEditor>/app-config.toml" DESTINATION "."
    COMPONENT MikotoDistribution EXCLUDE_FROM_ALL)
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/THIRD_PARTY.md" DESTINATION "Licenses"
    COMPONENT MikotoDistribution EXCLUDE_FROM_ALL)

# The player packages games, and becomes the game's executable.
if(TARGET MikotoRuntime)
    mikoto_distribute(MikotoRuntime "Player")
endif()

set(distribution "${CMAKE_BINARY_DIR}/Distribution/Mikoto")
add_custom_target(MikotoDistribution
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${distribution}"
    # What "cmake --install" runs, for the rules of this folder alone: some dependencies have none to run.
    COMMAND "${CMAKE_COMMAND}" "-DCMAKE_INSTALL_PREFIX=${distribution}" "-DCMAKE_INSTALL_CONFIG_NAME=$<CONFIG>"
        -DCMAKE_INSTALL_COMPONENT=MikotoDistribution -DCMAKE_INSTALL_LOCAL_ONLY=ON
        -P "${CMAKE_BINARY_DIR}/cmake_install.cmake"
    COMMENT "Putting the distribution into ${distribution}"
    USES_TERMINAL
    VERBATIM)
add_dependencies(MikotoDistribution MikotoEditor)

if(TARGET MikotoRuntime)
    add_dependencies(MikotoDistribution MikotoRuntime)
endif()
