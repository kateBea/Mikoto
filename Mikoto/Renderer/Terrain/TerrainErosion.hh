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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_EROSION_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_EROSION_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** Soil that slides from slopes too steep for it and comes to rest at their foot. */
    struct SlideErosionSettings {
        /** Slopes below this angle keep their soil, in degrees. */
        core::f32 mAngle{ 15.0f };

        /** The deepest cut of one stroke, in metres. */
        core::f32 mDepth{ 2.0f };

        /** Some spots hold their soil better than others: how much, and the spots' size in metres. */
        core::f32 mNoise{ 0.3f };
        core::f32 mNoiseSize{ 12.0f };

        MKT_NODISCARD auto operator==( const SlideErosionSettings & ) const -> bool = default;
    };

    /** Rain that runs downhill, takes soil where it is fast and leaves it where it slows down. */
    struct WaterErosionSettings {
        /** Metres of rain a second, and how unevenly it falls. */
        core::f32 mRain{ 0.03f };
        core::f32 mNoise{ 0.6f };
        core::f32 mNoiseSize{ 25.0f };

        /** How much soil the water can carry, and how fast it takes and leaves it. */
        core::f32 mCapacity{ 2.0f };
        core::f32 mDissolving{ 2.0f };
        core::f32 mDepositing{ 2.0f };

        /** The share of the water that dries up every second. */
        core::f32 mEvaporation{ 0.3f };

        /** How fast banks and ridges round off: low gives thin sharp gullies, high wide valleys. */
        core::f32 mSoftness{ 0.1f };

        /** The deepest cut of one stroke, in metres. */
        core::f32 mDepth{ 4.0f };

        MKT_NODISCARD auto operator==( const WaterErosionSettings & ) const -> bool = default;
    };

    /** A rectangle of grid points, the end excluded. */
    struct TerrainRegion {
        core::uint2 mFirst{};
        core::uint2 mEnd{};

        MKT_NODISCARD auto IsEmpty() const -> bool {
            return mEnd.x <= mFirst.x || mEnd.y <= mFirst.y;
        }

        MKT_NODISCARD auto GetSize() const -> core::uint2 {
            return mEnd - mFirst;
        }
    };

    /**
     * Erodes a height grid during one stroke. It keeps the stroke's water and the soil in it, and the
     * heights before it, so the depth limits hold for the whole stroke. Soil is only moved: what
     * the water still carries at the end is left where it is.
     *
     * Heights are metres. The mask, one value per point of the region a step works in, says how
     * strongly rain falls and soil loosens; soil may come to rest anywhere in the region.
     */
    class TerrainErosion final {
    public:
        /** @param heights The grid, which must outlive this object.
         * @param spacing Metres between points. */
        TerrainErosion( eastl::span<core::f32> heights, core::uint2 size, core::float2 spacing );

        auto Slide( const TerrainRegion &region, eastl::span<const core::f32> mask, const SlideErosionSettings &settings, core::f32 strength, core::u32 steps ) -> void;
        auto Rain( const TerrainRegion &region, eastl::span<const core::f32> mask, const WaterErosionSettings &settings, core::f32 seconds ) -> void;

        /** Leaves the soil still in the water, over @p region. */
        auto Settle( const TerrainRegion &region ) -> void;

    private:
        // [Internal types]
        enum Direction : core::u32 { eLeft, eRight, eBack, eFront, eDirectionCount };

        using Flux = eastl::array<core::f32, eDirectionCount>;

        // What a step makes of one point.
        struct Outcome {
            core::f32 mGround{};
            core::f32 mWater{};
            core::f32 mSoil{};
        };

    private:
        // [Internal usage]
        /** Rounds off what the water cut, not deeper than @p depth. */
        auto Soften( const TerrainRegion &region, eastl::span<const core::f32> mask, core::f32 share, core::f32 depth ) -> void;
        auto RainStep( const TerrainRegion &region, eastl::span<const core::f32> mask, const WaterErosionSettings &settings, core::f32 seconds ) -> void;

        MKT_NODISCARD auto GetIndex( core::uint2 point ) const -> core::usize;
        MKT_NODISCARD auto GetTilt( core::uint2 point, const TerrainRegion &region ) const -> core::f32;

    private:
        eastl::span<core::f32> mHeights{};
        core::uint2 mSize{};
        core::float2 mSpacing{};
        eastl::vector<core::f32> mBefore{};

        // The water: its depth, the soil it carries as metres of ground, and what flows out of each
        // point to its four neighbours in cubic metres a second.
        eastl::vector<core::f32> mWater{};
        eastl::vector<core::f32> mSoil{};
        eastl::vector<Flux> mFlux{};

        // By region point.
        eastl::vector<Outcome> mOutcomes{};
    };

    /** Smooth value noise in [0, 1]. */
    MKT_NODISCARD auto GetTerrainNoise( core::float2 position, core::u32 seed ) -> core::f32;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_EROSION_HH
