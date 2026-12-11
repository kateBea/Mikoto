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

# Physics implementation files. Public headers retain their existing include paths.
file(GLOB SOURCE_FILES CONFIGURE_DEPENDS Sources/*.cc)

target_sources(Mikoto PRIVATE ${SOURCE_FILES})

# The PhysicsWorld feature files instantiate many Jolt templates.
if(MSVC)
    file(GLOB PHYSICS_WORLD_SOURCES CONFIGURE_DEPENDS Sources/PhysicsWorld*.cc)
    set_property(SOURCE ${PHYSICS_WORLD_SOURCES} TARGET_DIRECTORY Mikoto
        APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
