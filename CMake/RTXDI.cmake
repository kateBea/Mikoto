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

# RTXDI's resampling, which the path tracer's ReSTIR passes include ( base/Restir_Bridge.slang ). Only its shader headers
# are used: they are fetched here, not kept in the repository, and deployed beside the engine's own shaders.
include(FetchContent)

FetchContent_Declare(mikoto_rtxdi
    URL https://codeload.github.com/NVIDIA-RTX/RTXDI-Library/zip/b67f61cd0bfa6792acbf5429bb29a68ee5cdd808
    URL_HASH SHA256=acb3de842f8f234af76303abc0c67c93b389be70bc3e5c9660248b2fef774e08
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    # A folder without a CMakeLists.txt: nothing of the library is built.
    SOURCE_SUBDIR Include)
FetchContent_MakeAvailable(mikoto_rtxdi)

function(mikoto_deploy_rtxdi target)
    FetchContent_GetProperties(mikoto_rtxdi SOURCE_DIR rtxdi_source)
    mikoto_deploy_folder(${target} "${rtxdi_source}/Include" Resources/Shaders/slang/vendor/rtxdi MikotoRtxdi.manifest)
    add_custom_command(TARGET ${target}Resources POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/Licenses/RTXDI"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${rtxdi_source}/LICENSE.txt" "$<TARGET_FILE_DIR:${target}>/Licenses/RTXDI"
        VERBATIM)
endfunction()
