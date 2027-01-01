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

#ifndef MIKOTO_SCENE_BOX_PRESENCE_HH
#define MIKOTO_SCENE_BOX_PRESENCE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /**
     * How much a place is in a box: 1 inside, and less and less around it until @p fadeDistance, in meters.
     * @param halfExtents From its center to its sides, in its own space.
     * @param world Where the box is. One without a size holds nothing.
     */
    MKT_NODISCARD auto GetBoxPresence( const core::float3 &halfExtents, core::f32 fadeDistance, const core::float4x4 &world, const core::float3 &position ) -> core::f32;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_BOX_PRESENCE_HH
