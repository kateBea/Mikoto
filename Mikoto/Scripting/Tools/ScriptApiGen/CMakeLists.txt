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

# MikotoScriptApiGen: a build-time tool that turns Scripting/Api/ScriptApi.yaml into the
# scripting API of every language. It runs on the build machine, so it links only
# the standard library and yaml-cpp, never the engine.

file(GLOB MIKOTO_SCRIPT_API_GEN_SOURCES CONFIGURE_DEPENDS Sources/*.cc)

add_executable(MikotoScriptApiGen ${MIKOTO_SCRIPT_API_GEN_SOURCES})
target_compile_features(MikotoScriptApiGen PRIVATE cxx_std_23)

if(TARGET yaml-cpp::yaml-cpp)
    target_link_libraries(MikotoScriptApiGen PRIVATE yaml-cpp::yaml-cpp)
else()
    target_link_libraries(MikotoScriptApiGen PRIVATE yaml-cpp)
endif()
