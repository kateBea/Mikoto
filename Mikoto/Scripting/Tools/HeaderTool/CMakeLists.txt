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

# MikotoHeaderTool: Unreal Header Tool's counterpart for native script modules.
# It reads the MKT_CLASS, MKT_PROPERTY, MKT_FUNCTION and MKT_ENUM markers in a module's headers
# and writes the source that describes those classes ( MikotoReflection.hh ). A module's build
# runs it before compiling ( ScriptBuilder.cc writes that build ). Standard library only.

file(GLOB MIKOTO_HEADER_TOOL_SOURCES CONFIGURE_DEPENDS Sources/*.cc)

add_executable(MikotoHeaderTool ${MIKOTO_HEADER_TOOL_SOURCES})
target_compile_features(MikotoHeaderTool PRIVATE cxx_std_23)

# The message names come from the generated ABI header, so the tool knows which methods are messages.
add_dependencies(MikotoHeaderTool MikotoScriptApi)
target_include_directories(MikotoHeaderTool PRIVATE "${MIKOTO_SCRIPT_API_GENERATED}")
