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

#ifndef MIKOTO_RENDERER_TERRAIN_TERRAIN_LAYERS_HH
#define MIKOTO_RENDERER_TERRAIN_TERRAIN_LAYERS_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/TerrainGeneration.hh>
#include <Renderer/Terrain/TerrainErosion.hh>
#include <Renderer/Terrain/TerrainMaps.hh>

namespace mikoto::renderer {

    /** What an edit layer holds. */
    enum class TerrainEditLayerKind : core::u32 {
        eSculpt, /**< what the brushes did */
        ePath,   /**< a road or a river bed along a spline */
        eErosion, /**< erodes everything below it */
        eCount,
    };

    /** One layer of a terrain's edits. Layers apply in order over the terrain's own heights, and can
     * be hidden, moved and faded without losing what is below. */
    struct TerrainEditLayer {
        eastl::string mName{ "Layer" };
        TerrainEditLayerKind mKind{ TerrainEditLayerKind::eSculpt };
        bool mIsVisible{ true };
        bool mIsLocked{};
        core::f32 mOpacity{ 1.0f };

        /**
         * Sculpt: the heights it adds, and the paint it puts over the layers below. Points whose
         * weights are all zero keep what is below.
         */
        asset::HeightmapHandle mHeights{};
        TerrainPaintMapHandle mPaint{};

        /**
         * Path: the actor with the spline, and metres of width, of falloff to each side and of depth
         * in its middle; zero depth is a flat road. It can paint a material layer too.
         */
        core::u64 mSpline{};
        core::f32 mWidth{ 8.0f };
        core::f32 mFalloff{ 6.0f };
        core::f32 mDepth{};
        bool mPaints{};
        core::u32 mPaintLayer{};

        // Erosion: rain, or sliding soil, for some seconds.
        bool mIsRain{ true };
        core::f32 mSeconds{ 5.0f };
        SlideErosionSettings mSlide{};
        WaterErosionSettings mRain{};

        MKT_NODISCARD auto operator==( const TerrainEditLayer & ) const -> bool = default;
    };

    /** A point of a path in the terrain's own space, in metres. */
    struct TerrainPathPoint {
        core::float3 mPosition{};
        core::f32 mWidth{ 1.0f }; /**< times the layer's width */

        MKT_NODISCARD auto operator==( const TerrainPathPoint & ) const -> bool = default;
    };

    using TerrainPath = eastl::vector<TerrainPathPoint>;

    /** @p base with the visible layers applied over it. Holes stay as they are.
     * @param getPath The points along a layer's spline; empty when the actor is gone. */
    MKT_NODISCARD auto ComposeTerrainLayers( const WorldDescription &world, const TerrainSurfaceSettings &surface, const TerrainMaps &base,
        eastl::span<const TerrainEditLayer> layers, const eastl::function<TerrainPath( core::u64 spline )> &getPath ) -> TerrainMaps;

    /** Records in a sculpt layer what a stroke did to the finished terrain. */
    auto AddToTerrainLayer( const WorldDescription &world, TerrainEditLayer &layer, const TerrainMaps &before, const TerrainMaps &after ) -> void;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TERRAIN_TERRAIN_LAYERS_HH
