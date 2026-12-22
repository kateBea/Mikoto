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

#ifndef MIKOTO_SCENE_SYSTEMS_SPRING_ARM_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_SPRING_ARM_SYSTEM_HH

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/SpringArmComponent.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Moves the cameras of spring arms ( SpringArmComponent ) in Play, after scripts, animation and
     * physics have moved their targets ( LateUpdate ). Each arm keeps its pivot's lag, the side and
     * aim blends and the collided length between updates; editing leaves cameras where they are.
     */
    class SpringArmSystem final : public WorldSystem {
    public:
        auto Detach( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;
        auto LateUpdate( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        // [Internal types]
        struct ArmState {
            core::double3 mPivot{};     // the lagged focus above the target
            core::f32 mSide{};          // -1 left shoulder, +1 right, between while swapping
            core::f32 mAim{};           // 0 to 1, the aim framing's weight
            core::f32 mLength{};        // the arm's length after collision, eased back out
            core::f32 mBaseFieldOfView{};// the camera's own, kept for mFieldOfView 0
            bool mStarted{};
        };

    private:
        // [Internal usage]
        auto UpdateArm( World &world, core::u64 id, SpringArmComponent &arm, core::f32 dt ) -> bool;

    private:
        ankerl::unordered_dense::map<core::u64, ArmState> mStates{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_SPRING_ARM_SYSTEM_HH
