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


#ifndef MIKOTO_GRAPHICS_CORE_OBSTACLES_HH
#define MIKOTO_GRAPHICS_CORE_OBSTACLES_HH

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::graphics {

    /** Something solid in the world: a box with round edges, which can also be a sphere or a capsule. */
    struct Obstacle {
        core::float4x4 mPose{ 1.0f }; /**< from metres around its middle to the world, without scale */
        core::float3 mHalfSize{};
        core::f32 mRounding{};
        core::float3 mVelocity{}; /**< metres per second */
    };

    /** Finds the simple colliders of a world and how fast they move, for effects that have to go around them. */
    class ObstacleTracker final {
    public:
        /** @param delta Seconds since the last call. */
        auto Update( const scene::World &world, core::f32 delta ) -> void;

        /** Forgets where they were: nothing has a speed in the next update. */
        auto Clear() -> void;

        MKT_NODISCARD auto GetObstacles() const -> const eastl::vector<Obstacle> & { return mObstacles; }

    private:
        eastl::vector<Obstacle> mObstacles{};
        ankerl::unordered_dense::map<core::u64, core::float3> mPlaces{};
    };
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CORE_OBSTACLES_HH
