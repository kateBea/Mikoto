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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_STROKE_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_STROKE_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/TerrainGeneration.hh>
#include <Renderer/Terrain/TerrainBrush.hh>
#include <Renderer/Terrain/TerrainErosion.hh>
#include <Renderer/Terrain/TerrainMaps.hh>

namespace mikoto::renderer {

    /** Ground picked up from a terrain: a mask from its lowest to its highest point. */
    struct TerrainClip {
        TerrainMaskHandle mMask{};
        core::f32 mHeight{}; /**< metres from black to white */
    };

    /**
     * Edits a terrain's maps with one tool, from the mouse button's press to its release, or with one
     * call from a script. It works on copies as floats, so small steps add up; GetMaps stores what
     * changed since the last call.
     */
    class TerrainStroke final {
    public:
        /** @param maps The terrain as it is. Maps of another size are fitted to the terrain's grid. */
        TerrainStroke( const WorldDescription &world, const TerrainSurfaceSettings &surface, TerrainMaps maps );

        /** Applies the brush once. @return Whether anything changed. */
        auto Apply( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool;

        /** Adds a mask at its full height, once. @param height Metres for white; negative digs. */
        auto Stamp( const TerrainDab &dab, const TerrainBrush &brush, core::f32 height ) -> bool;

        /** Joins two points with an even slope. */
        auto Ramp( core::float2 from, core::float2 to, const TerrainToolSettings &settings, core::f32 strength ) -> bool;

        /** Copies one half of the terrain onto the other, mirrored. @param axis 0 for x, 1 for z.
         * @param fromHigher Copies from the half with the higher coordinates. */
        auto Mirror( core::u32 axis, bool fromHigher ) -> bool;

        /** Lets the water of a hydro stroke settle. Call it before the last GetMaps. */
        auto Finish() -> void;

        MKT_NODISCARD auto GetMaps() -> const TerrainMaps &;

        /** The material weights on the terrain's grid: painted, or what height and slope give. */
        MKT_NODISCARD auto GetPaint() -> const TerrainPaintMap &;

        /** Metres in the terrain's own space. */
        MKT_NODISCARD auto GetHeight( core::float2 position ) const -> core::f32;

        /** Picks up the square of ground around @p position. */
        MKT_NODISCARD auto Copy( core::float2 position, core::f32 radius ) const -> TerrainClip;

        /** Whether some ground under the brush is steeper than @p angle, in degrees. */
        MKT_NODISCARD auto HasSlope( core::float2 position, core::f32 radius, core::f32 angle ) const -> bool;

    private:
        // [Internal usage]
        auto Touch( const TerrainRegion &region ) -> void;
        auto Erode( const TerrainDab &dab, const TerrainBrush &brush, const TerrainToolSettings &settings ) -> bool;
        auto Paint( const TerrainDab &dab, const TerrainBrush &brush, core::u32 layer ) -> bool;
        auto CutHoles( const TerrainDab &dab, const TerrainBrush &brush ) -> bool;

        auto PreparePaint() -> void;

        /** Calls @p change with every point's index and influence, and tells whether it changed one. */
        template<typename Change>
        auto ForBrush( const TerrainDab &dab, const TerrainBrush &brush, Change &&change ) -> bool;

        MKT_NODISCARD auto GetIndex( core::uint2 point ) const -> core::usize;
        MKT_NODISCARD auto GetPosition( core::uint2 point ) const -> core::float2;
        MKT_NODISCARD auto GetRegion( core::float2 position, core::f32 radius ) const -> TerrainRegion;

    private:
        WorldDescription mWorld{};
        TerrainSurfaceSettings mSurface{};
        TerrainMaps mMaps{};
        core::uint2 mSize{};

        // Metres above the base elevation.
        eastl::vector<core::f32> mHeights{};
        TerrainPaintMap mPaint{};
        TerrainHoleMap mHoles{};

        eastl::optional<TerrainErosion> mErosion{};
        TerrainRegion mEroded{};

        // What GetMaps has to store.
        TerrainRegion mTouched{};
        bool mPaintTouched{};
        bool mHolesTouched{};
        core::u32 mRandom{ 1 };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_STROKE_HH
