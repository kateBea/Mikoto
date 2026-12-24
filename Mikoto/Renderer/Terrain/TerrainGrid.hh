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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_GRID_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_GRID_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** A terrain's ground as shaders read it. Mirrors TerrainGrid in base/TerrainGrid_Helpers.slang;
     * a view's grids follow their count, kTerrainGridsOffset bytes in. */
    struct TerrainGrid {
        core::float4x4 mWorld{ 1.0f };
        core::float4x4 mWorldToLocal{ 1.0f };
        core::float2 mOrigin{};
        core::f32 mSpacing{};
        core::f32 mBaseElevation{};
        core::f32 mHeightScale{};
        core::f32 mRangeMinimum{};
        core::f32 mRangeSize{};
        core::u32 mFormat{}; /**< 1 for floats, 0 for 16 bits */
        core::u32 mColumns{};
        core::u32 mRows{};
        core::uint2 mReserved{};
        SPointer mHeights{};
        SPointer mHoles{};
    };

    inline constexpr core::usize kTerrainGridsOffset{ 16 };

    static_assert( sizeof( TerrainGrid ) == 192 );
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_GRID_HH
