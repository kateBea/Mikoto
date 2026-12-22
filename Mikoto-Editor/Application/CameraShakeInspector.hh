//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef MIKOTO_EDITOR_CAMERA_SHAKE_INSPECTOR_HH
#define MIKOTO_EDITOR_CAMERA_SHAKE_INSPECTOR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/CameraShakeSourceComponent.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** The Inspector's camera shake source section: playback and reach, the shake's timing and its
     * layers ( noise or wave channels, or keys ), with Play and Stop while the game runs. */
    class CameraShakeInspector final {
    public:
        /** True in the frame a value of the component changed. @p world plays the shake for @p owner in Play. */
        static auto DrawSource( scene::CameraShakeSourceComponent &source, scene::World *world, core::u64 owner ) -> bool;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_CAMERA_SHAKE_INSPECTOR_HH
