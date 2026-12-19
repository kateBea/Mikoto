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

# Video uses the engine's workers; demuxing and H.264 parsing stay on the CPU. Video/ holds
# everything about video: playback, parsing, the RHI-only decoder and converter, the world system.
file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc Video/Sources/*.cc)
target_sources(Mikoto PRIVATE ${SOURCE_FILES})

# Media Foundation remains for Content Browser poster frames ( VideoPreview ).
if(WIN32)
    target_link_libraries(Mikoto PRIVATE mfplat mfreadwrite mfuuid ole32)
endif()
