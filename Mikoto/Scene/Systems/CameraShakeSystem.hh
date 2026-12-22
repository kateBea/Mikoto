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

#ifndef MIKOTO_SCENE_SYSTEMS_CAMERA_SHAKE_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_CAMERA_SHAKE_SYSTEM_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Plays a world's camera shakes in Play ( World::GetCameraShakes ): starts the sources marked
     * Play on start, fades source shakes with the main camera's distance, and sums them after the
     * spring arms have placed the cameras. The game views add the sum to the main camera's view;
     * editing clears it.
     */
    class CameraShakeSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;
        auto LateUpdate( WorldFrame &frame ) -> void override;
        auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        bool mStarted{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_CAMERA_SHAKE_SYSTEM_HH
