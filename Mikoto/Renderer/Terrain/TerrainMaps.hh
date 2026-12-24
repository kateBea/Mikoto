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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_MAPS_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_MAPS_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Heightmap.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    inline constexpr core::u32 kTerrainSurfaceLayerCount{ 8 };

    /** How much of each material layer a point has, 255 for all of it. They add up to 255.
     * Mirrored by LoadTerrainWeights ( base/TerrainSurface_Helpers.slang ). */
    using TerrainWeights = eastl::array<core::ubyte, kTerrainSurfaceLayerCount>;

    /** Immutable layer weights, shared by scene copies and undo. */
    struct TerrainPaintMap {
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<TerrainWeights> mWeights{};
    };

    /** Immutable: which quads of the height grid are open, one bit each. A hole is neither drawn
     * nor solid. */
    struct TerrainHoleMap {
        // Quads, one fewer than samples per axis.
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<core::u32> mBits{};

        MKT_NODISCARD static auto GetWordCount( const core::u32 width, const core::u32 height ) -> core::usize {
            return ( static_cast<core::usize>( width ) * height + 31 ) / 32;
        }

        MKT_NODISCARD auto IsOpen( const core::u32 column, const core::u32 row ) const -> bool {
            const auto index{ static_cast<core::usize>( row ) * mWidth + column };
            return ( mBits[index / 32] >> ( index % 32 ) & 1u ) != 0;
        }
    };

    using TerrainPaintMapHandle = eastl::shared_ptr<const TerrainPaintMap>;
    using TerrainHoleMapHandle = eastl::shared_ptr<const TerrainHoleMap>;

    /** Everything a terrain is sculpted and painted with. Empty maps are flat ground, layers by
     * height and slope, and no holes. */
    struct TerrainMaps {
        asset::HeightmapHandle mHeights{};
        TerrainPaintMapHandle mPaint{};
        TerrainHoleMapHandle mHoles{};

        MKT_NODISCARD auto operator==( const TerrainMaps & ) const -> bool = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_MAPS_HH
