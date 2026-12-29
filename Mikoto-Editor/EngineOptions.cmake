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

# How the editor wants the engine built. The root CMakeLists.txt reads this before project(), where vcpkg decides which
# libraries it needs. Another value here counts from the next configuration on, and -D on the command line over it.

include("${CMAKE_CURRENT_LIST_DIR}/../CMake/Options.cmake")

mikoto_option(MKT_BUILD_SLANG "Build Slang with the engine instead of using the binaries in Mikoto/Vendor/Slang" OFF)
mikoto_option(MIKOTO_ENABLE_TRACY_PROFILING "Enable Tracy profiling" ON)
mikoto_option(MIKOTO_ENABLE_OPENVDB "Enable native cloud VDB authoring and interchange" ON)
mikoto_option(MIKOTO_ENABLE_DOTNET_SCRIPTING "Enable C# scripting through CoreCLR/hostfxr" ON)
