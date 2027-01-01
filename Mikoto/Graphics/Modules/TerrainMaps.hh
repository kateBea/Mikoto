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

#ifndef MIKOTO_GRAPHICS_TERRAIN_MAPS_HH
#define MIKOTO_GRAPHICS_TERRAIN_MAPS_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/Asset.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Heightmap.hh>
#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGTypes.hh>

#include <Material/ColorGradient.hh>

namespace mikoto::asset {
    class Model;
}// namespace mikoto::asset

namespace mikoto::graphics {

    // =================================================
    // Grass
    // =================================================

    inline constexpr core::f32 kMaxGrassViewDistance{ 2000.0f };

    /**
     * Procedural blades use two strips; custom meshes retain authored triangles.
     * Mirrored by base/Grass_Helpers.slang.
     */
    inline constexpr core::u32 kGrassLodCount{ 2 };
    inline constexpr core::u32 kGrassHighBladeVertexCount{ 15 };
    inline constexpr core::u32 kGrassLowBladeVertexCount{ 7 };

    /** The GPU's own records ( GrassTile, GrassCounter ), and how many tiles a description may have. */
    inline constexpr core::u32 kGrassTileBytes{ 24 };
    inline constexpr core::u32 kGrassCounterBytes{ 16 };
    inline constexpr core::u32 kGrassTileCapacity{ 16384 };
    inline constexpr core::u32 kMaxGrassBlades{ 1572864 };

    /** A static mesh choice. Positive weights are relative probabilities, not densities. */
    struct GrassMeshVariant {
        asset::AssetRef<asset::Model> mMesh{};
        core::u32 mMeshIndex{};
        core::f32 mWeight{ 1.0f };
        core::f32 mHeightScale{ 1.0f };
        core::f32 mWidthScale{ 1.0f };

        MKT_NODISCARD auto operator==( const GrassMeshVariant & ) const -> bool = default;
    };

    /** Per-landscape GrassFlow-derived placement, blade deformation and lighting.
     * Imported meshes use Y-up, independent texture UVs, and their selected
     * mesh's base-color/alpha material. Their rest height/width are normalized
     * once, so the same metre controls apply to generated blades and custom tufts.
     * World-anchored quadtree leaves control placement detail independently of
     * the two blade geometry LODs. A shared hierarchical root rank makes tile
     * subdivision invisible to density selection. GPU compaction remains bounded.
     * Root AO is a material approximation; it attenuates indirect sky lighting.
     * Reference: https://github.com/Mithzzx/Project-GrassFlow (MIT).
     */
    struct GrassSettings {
        bool mEnabled{};
        core::u32 mLayer{ 1 };
        core::u32 mSeed{ 721 };

        // Blades from a mesh.
        bool mUseCustomMesh{};
        asset::AssetRef<asset::Model> mMesh{};
        core::u32 mMeshIndex{};
        core::f32 mMeshWeight{ 1.0f };
        eastl::vector<GrassMeshVariant> mMeshVariants{};

        bool mOcclusionEnabled{ true };
        bool mCastShadows{ true };
        bool mContactShadows{ true };

        core::f32 mShadowDensity{ 1.0f };

        // Shape of a blade.
        core::f32 mDensity{ 64.0f };
        core::f32 mHeight{ .7f };
        core::f32 mWidth{ .045f };
        core::f32 mBend{ .3f };

        core::f32 mClumpSize{ 2.5f };
        core::f32 mClumpStrength{ .8f };
        core::f32 mHeightVariation{ .5f };

        core::f32 mViewDistance{ 250.0f };
        /**
         * Blade geometry morphs from the high strip to the low strip over this
         * interval. Imported meshes retain their authored topology at both LODs.
         */
        core::f32 mLodDistance{ 40.0f };
        core::f32 mFarLodDistance{ 100.0f };
        core::f32 mMinDensity{ .15f };

        core::f32 mWidthCompensation{ .8f };

        // Where it grows.
        core::f32 mMaxSlope{ 40.0f };
        core::f32 mMinElevation{ .5f };
        core::f32 mMaxElevation{ 10000.0f };

        // Wind.
        core::float2 mWindDirection{ 1.0f, .2f };
        core::f32 mWindSpeed{ 2.5f };
        core::f32 mWindStrength{ .35f };
        core::f32 mWindFrequency{ .05f };
        core::f32 mWindFlutter{ .1f };
        core::f32 mWindDistance{ 120.0f };

        // Shading.
        core::f32 mAmbientOcclusion{ .85f };
        core::f32 mSelfShadow{ .6f };
        core::f32 mRoughness{ .65f };
        core::f32 mTranslucency{ .6f };
        core::f32 mTranslucencyPower{ 3.0f };
        core::f32 mNormalRounding{ .3f };

        // Colours.
        core::f32 mDryAmount{ .15f };
        core::f32 mColorVariation{ .2f };
        core::float3 mRootColor{ .04f, .08f, .02f };
        core::float3 mMidColor{ .15f, .35f, .08f };
        core::float3 mTipColor{ .45f, .55f, .15f };
        core::float3 mDryColor{ .4f, .35f, .15f };

        /** Metres a blade reaches past the ground it grows on: up, or aside from its cell. */
        MKT_NODISCARD auto GetReach() const -> core::f32;

        MKT_NODISCARD auto operator==( const GrassSettings & ) const -> bool = default;
    };

    // =================================================
    // Work in rows
    // =================================================

    /** Splits @p rows over the task service's workers and waits: @p work gets the first row and the
     * one after the last. It must not write what another part reads. */
    auto ForRows( core::u32 rows, const eastl::function<void( core::u32 first, core::u32 end )> &work ) -> void;

    // =================================================
    // The grid
    // =================================================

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

    // =================================================
    // Maps
    // =================================================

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

    // =================================================
    // Mountains from noise
    // =================================================

    using TerrainSector = core::float2;

    /** Heights are stored in units of the height scale; a terrain flatter than this counts as this. */
    inline constexpr core::f32 kSmallestHeightScale{ 0.001f };

    /** Metres a layer's height map can raise the ground. */
    inline constexpr core::f32 kLargestTerrainRelief{ 2.0f };

    /** Layers of noise, each finer and weaker than the last. */
    struct FBMSettings {
        core::f32 mFrequency{ 1.0f };
        core::f32 mAmplitude{ 1.0f };
        core::f32 mPersistence{ 0.5f };
        core::f32 mLacunarity{ 2.7f };
        core::u32 mOctaves{ 7 };

        MKT_NODISCARD auto operator==( const FBMSettings & ) const -> bool = default;
    };

    /** The noise a new terrain is made of. */
    struct TerrainNoiseSettings {
        FBMSettings mFBM{};
        core::f32 mPerlinFrequency{ 8.0f };
        core::f32 mPerlinAmplitude{ 1.0f };

        /** 0 = normalized fBm; 1 = the separate single-octave Perlin layer. */
        core::f32 mPerlinBlend{ 0.25f };
        core::float2 mOffset{};

        MKT_NODISCARD auto IsValid() const -> bool;
        MKT_NODISCARD auto operator==( const TerrainNoiseSettings & ) const -> bool = default;
    };

    /** How a ground layer meets its neighbors. */
    enum class LayerBlendType {
        eWeight,
        eAlpha,
        eHeight,
    };

    /** A ground material of a terrain. */
    struct TerrainLayerDescription : public core::ReferenceCounted<TerrainLayerDescription> {
        asset::AssetRef<asset::Texture> mAlbedo{};
        asset::AssetRef<asset::Texture> mNormal{};
        asset::AssetRef<asset::Texture> mHeight{};

        core::float2 mTiling{ 1.0f, 1.0f };
        core::f32 mRoughness{ 0.8f };

        LayerBlendType mBlendType{ LayerBlendType::eWeight };
    };

    using TerrainLayerHandle = core::Ref<TerrainLayerDescription>;

    /** A weight-blended landscape layer. UV scale is repeats per world metre. */
    struct TerrainSurfaceLayer {
        eastl::string mName{ "Layer" };
        
        asset::AssetRef<asset::Texture> mAlbedo{};
        asset::AssetRef<asset::Texture> mNormal{};
        asset::AssetRef<asset::Texture> mHeight{};
        
        core::float3 mTint{ 1.0f };
        core::float2 mUVScale{ .1f };
        core::float2 mHeightRange{ 0.0f, 1.0f };
        core::f32 mRoughness{ .8f };
        core::f32 mNormalStrength{ 1.0f };
        core::f32 mSlopeInfluence{};

        /**
         * How far white in the height map raises the ground near the camera, in metres. Only what is
         * drawn: nothing stands on it.
         */
        core::f32 mRelief{};

        /** Whether unpainted ground shows it by its height and slope. Other layers are only painted. */
        bool mIsAutomatic{ true };

        MKT_NODISCARD auto operator==( const TerrainSurfaceLayer & ) const -> bool = default;
    };

    /** How a terrain looks: its layers, their blending and its grass. */
    struct TerrainSurfaceSettings {
        TerrainSurfaceSettings();

        GrassSettings mGrass{};
        material::ColorGradientSettings mElevationGradient{ .mRange = core::float4{ 0.0f, 100.0f, 1.0f, 0.0f }, .mOptions = core::uint4{ 0u, 3u, 2u, 0u } };
        eastl::array<TerrainSurfaceLayer, kTerrainSurfaceLayerCount> mLayers{};
        
        core::f32 mBlendWidth{ .1f };
        core::f32 mHeightBlendWidth{ .2f };
        
        bool mHeightBlendEnabled{ true };
        bool mShowElevationColors{};
        /**
         * Bake the blended layers into a virtual texture ( TerrainVirtualTexture ) instead of
         * evaluating them per pixel.
         */
        bool mVirtualTexture{};

        /**
         * The decals the terrain receives: its decal layers ( scene::kDecalLayer* ) and the channels it
         * takes ( scene::kDecalChannel* ). Every bit set takes them all.
         */
        core::u32 mDecalLayers{ ~0u };
        core::u32 mDecalChannels{ ~0u };

        MKT_NODISCARD auto operator==( const TerrainSurfaceSettings & ) const -> bool = default;
    };

    /** A terrain's size, resolution and heights. */
    struct WorldDescription {
        /** Terrain origin (XZ) */
        TerrainSector mOrigin{ 0.0f, 0.0f };

        // Terrain topology
        core::u32 mQuadsPerSection{ 63 };
        core::u32 mSectionsPerComponent{ 1 };
        core::u32 mComponentsX{ 8 };
        core::u32 mComponentsY{ 8 };

        // Terrain scale
        float mVertexSpacing{ 1.0f };
        float mHeightScale{ 100.0f };
        float mBaseElevation{ 0.0f };

        // Linear RGB colors for the unlit elevation ramp.
        core::float3 mLowColor{ 0.06f, 0.22f, 0.08f };
        core::float3 mMiddleColor{ 0.42f, 0.32f, 0.14f };
        core::float3 mHighColor{ 0.90f, 0.93f, 0.96f };

        /** How heights are stored: 16 bits, or 32 for terrain so tall that their steps show. */
        asset::HeightPrecision mPrecision{ asset::HeightPrecision::e16Bit };

        MKT_NODISCARD auto GetQuadsPerComponent() const -> core::u32;
        MKT_NODISCARD auto GetResolutionX() const -> core::u32;
        MKT_NODISCARD auto GetResolutionY() const -> core::u32;
        MKT_NODISCARD auto GetTotalComponents() const -> core::u32;
        MKT_NODISCARD auto GetWorldSize() const -> TerrainSector;
    };

    /** Bound the resident grid before allocation or resolution calculations. */
    MKT_NODISCARD auto IsTerrainDescriptionValid( const WorldDescription &description ) -> bool;

    /** The layers unpainted ground shows, from its height ( in units of the height scale ) and slope. */
    MKT_NODISCARD auto GetAutomaticTerrainWeights( core::f32 height, core::f32 normalY, const TerrainSurfaceSettings &surface ) -> TerrainWeights;
    MKT_NODISCARD auto IntersectTerrain( const WorldDescription &world, const eastl::shared_ptr<const asset::Heightmap> &heights, core::float3 origin, core::float3 direction, core::float3 &position ) -> bool;

    /** A generation request owns its immutable settings and eventual image.
     * Readback completes on the render thread. Holding this request in the callback
     * avoids accessing a removed entity or replacing newer editor settings.
     */
    class TerrainNoiseGeneration : public core::RevisionTracked {
    public:
        explicit TerrainNoiseGeneration( const TerrainNoiseSettings &settings );

        auto Fail( const eastl::string &error ) -> void;
        auto Complete( asset::ImageHandle image ) -> void;

        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetSettings() const -> TerrainNoiseSettings;
        MKT_NODISCARD auto GetHeightmap() const -> eastl::shared_ptr<const asset::Heightmap>;

    private:
        eastl::string mError{};
        TerrainNoiseSettings mSettings{};
        eastl::shared_ptr<const asset::Heightmap> mHeightmap{};
    };

    // =================================================
    // Erosion
    // =================================================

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

    // =================================================
    // Layers of the ground
    // =================================================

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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_TERRAIN_MAPS_HH
