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

#ifndef MIKOTO_SCENE_SYSTEMS_ANIMATOR_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_ANIMATOR_SYSTEM_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Animation/Animator.hh>

#include <Scene/Components/AnimationComponents.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /** Animates the world's characters: tells each rig where its goals are and what ground is under the
     * feet, has all poses made side by side, then moves the actors by the clips' root motion. Far
     * characters move at a lower rate. */
    class AnimatorSystem final : public WorldSystem {
    public:
        auto OnClear( World &world ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        // [Internal usage]
        static auto PlaceGoals( const World &world, const Actor &actor, const AnimatorComponent &component, animation::RigInstance &rig ) -> void;
        static auto FindGround( const World &world, const Actor &actor, animation::RigInstance &rig ) -> void;
        static auto MoveActor( World &world, Actor &actor, const animation::RootStep &step, core::f32 seconds ) -> void;

        MKT_NODISCARD static auto GetDetail( const World &world, const Actor &actor, core::u64 animator ) -> animation::AnimationDetail;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_ANIMATOR_SYSTEM_HH
