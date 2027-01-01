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

#ifndef MIKOTO_SCENE_SYSTEMS_KEEP_IN_VIEW_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_KEEP_IN_VIEW_SYSTEM_HH

#include <EASTL/vector.h>

#include <entt/entity/fwd.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/KeepInViewComponent.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /** Fades what is between the main camera and actors with a KeepInViewComponent, while the game runs. */
    class KeepInViewSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        // [Internal types]

        /** The way from the camera to an actor. */
        struct Sight {
            core::float3 mCamera{};
            core::float3 mActor{};
            KeepInViewComponent mSettings{};
            entt::entity mOwner{};
        };

    private:
        // [Internal usage]
        auto FindSights( World &world ) -> void;
        auto Consider( World &world, entt::entity entity, const core::float4x4 &transform, const core::float3 &center, const core::float3 &extent, core::f32 seconds ) -> void;

        /** What of it fades, and how fast; null for nothing. */
        MKT_NODISCARD auto FindSight( const World &world, entt::entity owner, const core::float4x4 &transform, const core::float3 &center, const core::float3 &extent ) const -> const Sight *;

    private:
        eastl::vector<Sight> mSights{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_KEEP_IN_VIEW_SYSTEM_HH
