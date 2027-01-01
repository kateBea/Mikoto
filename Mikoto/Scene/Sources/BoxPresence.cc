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

#include <glm/glm.hpp>

#include <Scene/BoxPresence.hh>

namespace mikoto::scene {

    auto GetBoxPresence( const core::float3 &halfExtents, const core::f32 fadeDistance, const core::float4x4 &world, const core::float3 &position ) -> core::f32 {
        static constexpr core::f32 kSmallestVolume{ 1e-8f };

        if ( glm::abs( glm::determinant( core::float3x3{ world } ) ) < kSmallestVolume ) {
            return 0.0f;
        }

        const core::float3 local{ glm::inverse( world ) * core::float4{ position, 1.0f } };

        if ( glm::all( glm::lessThanEqual( glm::abs( local ), halfExtents ) ) ) {
            return 1.0f;
        }

        if ( fadeDistance <= 0.0f ) {
            return 0.0f;
        }

        const core::float3 nearest{ world * core::float4{ glm::clamp( local, -halfExtents, halfExtents ), 1.0f } };
        return glm::clamp( 1.0f - glm::length( position - nearest ) / fadeDistance, 0.0f, 1.0f );
    }
}// namespace mikoto::scene
